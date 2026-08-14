#include "analysis/types.h"
#include "analysis/harmony.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace rpos {
namespace {

constexpr double kHopSeconds = 0.01;
constexpr double kWinSeconds = 0.02;
constexpr double kMinOnsetGap = 0.05;
constexpr double kMinBpm = 60.0;
constexpr double kMaxBpm = 180.0;
constexpr double kAudioTempoConfidenceCap = 0.8;

double median_sorted(std::vector<double> values) {
  if (values.empty()) {
    return 0.0;
  }
  std::sort(values.begin(), values.end());
  const std::size_t mid = values.size() / 2;
  if (values.size() % 2 == 0) {
    return 0.5 * (values[mid - 1] + values[mid]);
  }
  return values[mid];
}

double stddev(const std::vector<double>& values, double mean) {
  if (values.size() < 2) {
    return 0.0;
  }
  double acc = 0.0;
  for (double value : values) {
    const double d = value - mean;
    acc += d * d;
  }
  return std::sqrt(acc / static_cast<double>(values.size()));
}

std::vector<double> rms_envelope(const float* samples, int n, int hop, int win) {
  std::vector<double> env;
  if (n <= 0 || hop <= 0 || win <= 0) {
    return env;
  }
  env.reserve(static_cast<std::size_t>(n / hop) + 1);
  for (int i = 0; i < n; i += hop) {
    const int end = (std::min)(i + win, n);
    double acc = 0.0;
    int count = 0;
    for (int j = i; j < end; ++j) {
      const double v = samples[j];
      acc += v * v;
      ++count;
    }
    env.push_back(count > 0 ? std::sqrt(acc / static_cast<double>(count)) : 0.0);
  }
  return env;
}

double fold_bpm(double bpm) {
  while (bpm > 0.0 && bpm < kMinBpm) {
    bpm *= 2.0;
  }
  while (bpm > kMaxBpm) {
    bpm *= 0.5;
  }
  if (!std::isfinite(bpm) || bpm < kMinBpm || bpm > kMaxBpm) {
    return 0.0;
  }
  return bpm;
}

double prefer_project_octave(double bpm, double project_bpm) {
  if (bpm <= 0.0) {
    return 0.0;
  }
  const double candidates[] = {bpm, bpm * 2.0, bpm * 0.5};
  double best = bpm;
  double best_err = 1e9;
  for (double candidate : candidates) {
    const double folded = fold_bpm(candidate);
    if (folded <= 0.0) {
      continue;
    }
    const double err = std::fabs(folded - project_bpm);
    if (err < best_err) {
      best_err = err;
      best = folded;
    }
  }
  if (project_bpm > 1.0 && best_err <= 8.0) {
    return best;
  }
  return fold_bpm(bpm);
}

}  // namespace

SourceAnalysisResult analyze_audio_source(const float* samples, int sample_count, int sample_rate,
                                          const AnalysisContext& ctx) {
  SourceAnalysisResult result;
  result.source_kind = "audio";
  result.start_seconds = ctx.start_seconds;
  result.length_seconds = ctx.length_seconds;
  result.project_bpm = ctx.project_bpm;
  result.numerator = ctx.numerator;
  result.denominator = ctx.denominator;
  result.bpm = ctx.project_bpm;
  result.bpm_confidence = 0.25;
  result.tempo_source = "project_tempo_map";

  if (!samples || sample_count <= 0 || sample_rate < 8000) {
    fill_groove_from_onsets(&result);
    fill_harmony_from_audio(nullptr, 0, 0, &result);
    return result;
  }

  const int hop = (std::max)(1, static_cast<int>(std::round(kHopSeconds * sample_rate)));
  const int win = (std::max)(hop, static_cast<int>(std::round(kWinSeconds * sample_rate)));
  const std::vector<double> rms = rms_envelope(samples, sample_count, hop, win);
  if (rms.empty()) {
    fill_groove_from_onsets(&result);
    fill_harmony_from_audio(samples, sample_count, sample_rate, &result);
    return result;
  }

  double peak_rms = 0.0;
  for (double value : rms) {
    peak_rms = (std::max)(peak_rms, value);
  }
  const double hop_s = static_cast<double>(hop) / static_cast<double>(sample_rate);

  result.dynamics.reserve(rms.size());
  for (std::size_t i = 0; i < rms.size(); ++i) {
    AnalysisDynamicsPoint point;
    point.seconds = ctx.start_seconds + static_cast<double>(i) * hop_s;
    point.value = peak_rms > 1e-9 ? rms[i] / peak_rms : 0.0;
    result.dynamics.push_back(point);
  }

  std::vector<double> novelty(rms.size(), 0.0);
  double novelty_peak = 0.0;
  double novelty_sum = 0.0;
  if (!rms.empty()) {
    novelty[0] = rms[0];
    novelty_peak = rms[0];
    novelty_sum = rms[0];
  }
  for (std::size_t i = 1; i < rms.size(); ++i) {
    const double delta = rms[i] - rms[i - 1];
    novelty[i] = delta > 0.0 ? delta : 0.0;
    novelty_peak = (std::max)(novelty_peak, novelty[i]);
    novelty_sum += novelty[i];
  }
  const double novelty_mean = novelty.empty() ? 0.0 : novelty_sum / static_cast<double>(novelty.size());
  const double threshold = (std::max)(novelty_mean * 2.5, novelty_peak * 0.18);

  const int min_gap = (std::max)(1, static_cast<int>(std::round(kMinOnsetGap / hop_s)));
  int last_idx = -min_gap;
  for (std::size_t i = 0; i < novelty.size(); ++i) {
    if (novelty[i] < threshold) {
      continue;
    }
    const double prev = i == 0 ? 0.0 : novelty[i - 1];
    const double next = i + 1 < novelty.size() ? novelty[i + 1] : 0.0;
    if (novelty[i] < prev || novelty[i] < next) {
      continue;
    }
    if (static_cast<int>(i) - last_idx < min_gap) {
      if (!result.onsets.empty() && novelty[i] > result.onsets.back().strength * novelty_peak) {
        result.onsets.back().seconds = ctx.start_seconds + static_cast<double>(i) * hop_s;
        result.onsets.back().strength = novelty_peak > 1e-12 ? novelty[i] / novelty_peak : 0.0;
      }
      continue;
    }
    AnalysisOnset onset;
    onset.seconds = ctx.start_seconds + static_cast<double>(i) * hop_s;
    onset.strength = novelty_peak > 1e-12 ? novelty[i] / novelty_peak : 0.0;
    onset.confidence = 0.7;
    result.onsets.push_back(onset);
    last_idx = static_cast<int>(i);
  }

  std::vector<double> iois;
  for (std::size_t i = 1; i < result.onsets.size(); ++i) {
    const double dt = result.onsets[i].seconds - result.onsets[i - 1].seconds;
    if (dt >= 60.0 / kMaxBpm && dt <= 60.0 / kMinBpm) {
      iois.push_back(dt);
    }
  }
  if (iois.size() >= 3) {
    const double median_ioi = median_sorted(iois);
    if (median_ioi > 1e-6) {
      const double raw_bpm = 60.0 / median_ioi;
      const double bpm = prefer_project_octave(raw_bpm, ctx.project_bpm);
      if (bpm > 0.0) {
        const double mean = std::accumulate(iois.begin(), iois.end(), 0.0) / static_cast<double>(iois.size());
        const double rel = mean > 1e-9 ? stddev(iois, mean) / mean : 1.0;
        result.bpm = bpm;
        result.bpm_confidence = kAudioTempoConfidenceCap * (1.0 - std::clamp(rel, 0.0, 1.0));
        result.bpm_confidence = std::clamp(result.bpm_confidence, 0.35, kAudioTempoConfidenceCap);
        result.tempo_source = "estimated";
      }
    }
  }

  if (result.tempo_source == "estimated" && !result.onsets.empty() && result.bpm > 1.0) {
    const double beat_dur = 60.0 / result.bpm;
    double t = result.onsets.front().seconds;
    while (t > ctx.start_seconds + 1e-6) {
      t -= beat_dur;
    }
    if (t < ctx.start_seconds - 1e-6) {
      t += beat_dur;
    }
    const double end = ctx.start_seconds + ctx.length_seconds;
    while (t < end - 1e-6) {
      if (t + 1e-9 >= ctx.start_seconds) {
        result.beat_seconds.push_back(t);
      }
      t += beat_dur;
    }
  }

  fill_groove_from_onsets(&result);
  fill_harmony_from_audio(samples, sample_count, sample_rate, &result);
  return result;
}

}  // namespace rpos
