#pragma once

#include <string>
#include <vector>

namespace rpos {

struct MidiSourceEvent {
  double start_seconds = 0.0;
  double length_seconds = 0.0;
  int pitch = 0;
  int velocity = 0;
};

struct AnalysisOnset {
  double seconds = 0.0;
  double strength = 0.0;
  double confidence = 0.0;
};

struct AnalysisDynamicsPoint {
  double seconds = 0.0;
  double value = 0.0;
};

struct AnalysisGroove {
  int note_count = 0;
  int onset_count = 0;
  double mean_ioi_seconds = 0.0;
  double ioi_std_seconds = 0.0;
  double density_per_bar = 0.0;
};

struct AnalysisChordEvent {
  double start_seconds = 0.0;
  double length_seconds = 0.0;
  int root_pc = 0;
  std::string root_name;
  std::string quality;
  std::string symbol;
  double confidence = 0.0;
  std::vector<int> pitch_classes;
};

struct AnalysisHarmony {
  int key_pc = 0;
  std::string key_root = "C";
  std::string mode = "major";
  double key_confidence = 0.0;
  std::vector<AnalysisChordEvent> chords;
};

struct AnalysisContext {
  double start_seconds = 0.0;
  double length_seconds = 0.0;
  double project_bpm = 120.0;
  int numerator = 4;
  int denominator = 4;
};

struct SourceAnalysisResult {
  std::string source_kind;
  double start_seconds = 0.0;
  double length_seconds = 0.0;
  double bpm = 120.0;
  double bpm_confidence = 0.0;
  std::string tempo_source;
  double project_bpm = 120.0;
  int numerator = 4;
  int denominator = 4;
  std::vector<double> beat_seconds;
  std::vector<AnalysisOnset> onsets;
  std::vector<AnalysisDynamicsPoint> dynamics;
  std::vector<MidiSourceEvent> notes;
  AnalysisGroove groove;
  AnalysisHarmony harmony;
};

SourceAnalysisResult analyze_midi_source(const std::vector<MidiSourceEvent>& notes, const AnalysisContext& ctx);
SourceAnalysisResult analyze_audio_source(const float* samples, int sample_count, int sample_rate,
                                          const AnalysisContext& ctx);
void fill_groove_from_onsets(SourceAnalysisResult* result);

}  // namespace rpos
