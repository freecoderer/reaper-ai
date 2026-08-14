#include "analysis/types.h"
#include "analysis/harmony.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace rpos {
namespace {

double seconds_per_bar(double bpm, int numerator, int denominator) {
  const double used_bpm = bpm > 1.0 ? bpm : 120.0;
  const int used_num = numerator > 0 ? numerator : 4;
  const int used_den = denominator > 0 ? denominator : 4;
  return (60.0 / used_bpm) * (static_cast<double>(used_num) * 4.0 / static_cast<double>(used_den));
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

}  // namespace

void fill_groove_from_onsets(SourceAnalysisResult* result) {
  if (!result) {
    return;
  }
  result->groove.onset_count = static_cast<int>(result->onsets.size());
  result->groove.note_count = static_cast<int>(result->notes.size());
  std::vector<double> iois;
  iois.reserve(result->onsets.size());
  for (std::size_t i = 1; i < result->onsets.size(); ++i) {
    const double dt = result->onsets[i].seconds - result->onsets[i - 1].seconds;
    if (dt > 1e-4) {
      iois.push_back(dt);
    }
  }
  if (!iois.empty()) {
    const double sum = std::accumulate(iois.begin(), iois.end(), 0.0);
    result->groove.mean_ioi_seconds = sum / static_cast<double>(iois.size());
    result->groove.ioi_std_seconds = stddev(iois, result->groove.mean_ioi_seconds);
  }
  const double bar = seconds_per_bar(result->bpm > 1.0 ? result->bpm : result->project_bpm, result->numerator,
                                     result->denominator);
  const double bars = result->length_seconds > 0.0 && bar > 1e-9 ? result->length_seconds / bar : 0.0;
  result->groove.density_per_bar =
      bars > 1e-6 ? static_cast<double>(result->groove.onset_count) / bars : 0.0;
}

SourceAnalysisResult analyze_midi_source(const std::vector<MidiSourceEvent>& notes, const AnalysisContext& ctx) {
  SourceAnalysisResult result;
  result.source_kind = "midi";
  result.start_seconds = ctx.start_seconds;
  result.length_seconds = ctx.length_seconds;
  result.project_bpm = ctx.project_bpm;
  result.bpm = ctx.project_bpm;
  result.bpm_confidence = 1.0;
  result.tempo_source = "project_tempo_map";
  result.numerator = ctx.numerator;
  result.denominator = ctx.denominator;
  result.notes = notes;

  std::vector<MidiSourceEvent> sorted = notes;
  std::sort(sorted.begin(), sorted.end(), [](const MidiSourceEvent& a, const MidiSourceEvent& b) {
    if (a.start_seconds != b.start_seconds) {
      return a.start_seconds < b.start_seconds;
    }
    return a.pitch < b.pitch;
  });

  constexpr double kChordWindow = 1e-4;
  for (const MidiSourceEvent& note : sorted) {
    if (result.onsets.empty() || note.start_seconds - result.onsets.back().seconds > kChordWindow) {
      AnalysisOnset onset;
      onset.seconds = note.start_seconds;
      onset.strength = std::clamp(note.velocity / 127.0, 0.0, 1.0);
      onset.confidence = 1.0;
      result.onsets.push_back(onset);
      AnalysisDynamicsPoint point;
      point.seconds = note.start_seconds;
      point.value = onset.strength;
      result.dynamics.push_back(point);
    } else {
      const double strength = std::clamp(note.velocity / 127.0, 0.0, 1.0);
      if (strength > result.onsets.back().strength) {
        result.onsets.back().strength = strength;
        result.dynamics.back().value = strength;
      }
    }
  }

  fill_groove_from_onsets(&result);
  result.groove.note_count = static_cast<int>(notes.size());
  fill_harmony_from_midi(&result);
  return result;
}

}  // namespace rpos
