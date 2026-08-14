#include "analysis/types.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                                     \
    }                                                                               \
  } while (0)

namespace {

bool close(double actual, double expected, double tol) {
  return std::fabs(actual - expected) <= tol;
}

std::vector<float> click_track(int sample_rate, double bpm, int beats, double amplitude) {
  const double beat_dur = 60.0 / bpm;
  const int n = static_cast<int>(std::round(static_cast<double>(beats) * beat_dur * sample_rate));
  std::vector<float> samples(static_cast<std::size_t>(n), 0.0f);
  const int click_len = (std::max)(32, sample_rate / 400);
  for (int beat = 0; beat < beats; ++beat) {
    const int start = static_cast<int>(std::round(static_cast<double>(beat) * beat_dur * sample_rate));
    for (int i = 0; i < click_len && start + i < n; ++i) {
      const float env = 1.0f - static_cast<float>(i) / static_cast<float>(click_len);
      samples[static_cast<std::size_t>(start + i)] = static_cast<float>(amplitude) * env;
    }
  }
  return samples;
}

}  // namespace

int main() {
  rpos::AnalysisContext ctx;
  ctx.start_seconds = 0.0;
  ctx.length_seconds = 2.0;
  ctx.project_bpm = 120.0;
  ctx.numerator = 4;
  ctx.denominator = 4;

  {
    std::vector<rpos::MidiSourceEvent> notes = {
        {0.0, 0.4, 60, 32},
        {0.5, 0.4, 64, 64},
        {1.0, 0.4, 67, 96},
        {1.5, 0.4, 72, 127},
        {1.5, 0.4, 76, 100},
    };
    const rpos::SourceAnalysisResult result = rpos::analyze_midi_source(notes, ctx);
    CHECK(result.source_kind == "midi");
    CHECK(result.tempo_source == "project_tempo_map");
    CHECK(close(result.bpm, 120.0, 1e-9));
    CHECK(close(result.bpm_confidence, 1.0, 1e-9));
    CHECK(result.onsets.size() == 4);
    CHECK(close(result.onsets[0].seconds, 0.0, 1e-9));
    CHECK(close(result.onsets[1].seconds, 0.5, 1e-9));
    CHECK(close(result.onsets[2].seconds, 1.0, 1e-9));
    CHECK(close(result.onsets[3].seconds, 1.5, 1e-9));
    CHECK(close(result.onsets[0].strength, 32.0 / 127.0, 1e-9));
    CHECK(close(result.onsets[1].strength, 64.0 / 127.0, 1e-9));
    CHECK(close(result.onsets[2].strength, 96.0 / 127.0, 1e-9));
    CHECK(close(result.onsets[3].strength, 127.0 / 127.0, 1e-9));
    CHECK(result.dynamics.size() == 4);
    CHECK(close(result.dynamics[3].value, 1.0, 1e-9));
    CHECK(result.notes.size() == 5);
    CHECK(result.groove.note_count == 5);
    CHECK(result.groove.onset_count == 4);
    CHECK(close(result.groove.mean_ioi_seconds, 0.5, 1e-9));
    CHECK(result.harmony.key_confidence > 0.3);
    CHECK(!result.harmony.chords.empty());
    CHECK(result.harmony.chords.front().root_pc == 0);
  }

  {
    rpos::AnalysisContext chord_ctx = ctx;
    chord_ctx.length_seconds = 4.0;
    std::vector<rpos::MidiSourceEvent> chords = {
        {0.0, 1.9, 48, 96}, {0.0, 1.9, 52, 90}, {0.0, 1.9, 55, 90},
        {2.0, 1.9, 55, 96}, {2.0, 1.9, 59, 90}, {2.0, 1.9, 62, 90},
    };
    const rpos::SourceAnalysisResult result = rpos::analyze_midi_source(chords, chord_ctx);
    CHECK(result.harmony.key_pc == 0);
    CHECK(result.harmony.chords.size() >= 2);
    CHECK(result.harmony.chords.front().root_pc == 0);
    bool found_g = false;
    for (const rpos::AnalysisChordEvent& chord : result.harmony.chords) {
      if (chord.root_pc == 7) {
        found_g = true;
        CHECK(close(chord.start_seconds, 2.0, 0.05));
      }
    }
    CHECK(found_g);
  }

  {
    const int sr = 22050;
    auto samples = click_track(sr, 120.0, 8, 0.9);
    rpos::AnalysisContext audio_ctx = ctx;
    audio_ctx.length_seconds = 8.0 * (60.0 / 120.0);
    const rpos::SourceAnalysisResult result =
        rpos::analyze_audio_source(samples.data(), static_cast<int>(samples.size()), sr, audio_ctx);
    CHECK(result.source_kind == "audio");
    CHECK(result.tempo_source == "estimated");
    CHECK(result.bpm_confidence > 0.0);
    CHECK(result.bpm_confidence <= 0.8 + 1e-9);
    CHECK(close(result.bpm, 120.0, 3.0));
    CHECK(result.onsets.size() >= 7);
    CHECK(result.onsets.size() <= 10);
    CHECK(close(result.onsets.front().seconds, audio_ctx.start_seconds, 0.05));
    CHECK(!result.dynamics.empty());
    CHECK(result.notes.empty());
    CHECK(!result.harmony.chords.empty());
    CHECK(result.harmony.key_confidence <= 0.8 + 1e-9);
  }

  {
    const int sr = 22050;
    const auto hz = [](int midi) { return 440.0 * std::pow(2.0, (midi - 69) / 12.0); };
    const int n = static_cast<int>(std::round(4.0 * sr));
    std::vector<float> samples(static_cast<std::size_t>(n), 0.0f);
    const double two_pi = 6.283185307179586;
    for (int i = 0; i < n; ++i) {
      const double t = static_cast<double>(i) / static_cast<double>(sr);
      const bool second_half = t >= 2.0;
      const int a = second_half ? 55 : 48;
      const int b = second_half ? 59 : 52;
      const int c = second_half ? 62 : 55;
      samples[static_cast<std::size_t>(i)] = static_cast<float>(
          0.22 * (std::sin(two_pi * hz(a) * t) + std::sin(two_pi * hz(b) * t) + std::sin(two_pi * hz(c) * t)));
    }
    rpos::AnalysisContext audio_ctx = ctx;
    audio_ctx.length_seconds = 4.0;
    const rpos::SourceAnalysisResult result =
        rpos::analyze_audio_source(samples.data(), static_cast<int>(samples.size()), sr, audio_ctx);
    CHECK(result.source_kind == "audio");
    CHECK(result.notes.empty());
    CHECK(!result.harmony.chords.empty());
    CHECK(result.harmony.key_pc == 0 || result.harmony.key_pc == 7);
    CHECK(result.harmony.key_confidence < 1.0);
  }

  std::printf("analysis_tests: ok\n");
  return 0;
}
