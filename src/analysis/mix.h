#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace rpos {

struct MixPcm {
  std::vector<float> interleaved;
  int channels = 0;
  int sample_rate = 0;
};

struct MixAnalysis {
  bool ok = false;
  bool silent = false;
  std::string error;
  std::string path;
  int sample_rate = 0;
  int channels = 0;
  int frames = 0;
  double duration_seconds = 0.0;
  double sample_peak = 0.0;
  double sample_peak_db = -120.0;
  double true_peak = 0.0;
  double true_peak_db = -120.0;
  double rms = 0.0;
  double rms_db = -120.0;
  double crest_db = 0.0;
  double integrated_lufs = -70.0;
  double short_term_lufs = -70.0;
  double loudness_range_lu = 0.0;
  double low_energy = 0.0;
  double mid_energy = 0.0;
  double high_energy = 0.0;
  double stereo_correlation = 1.0;
  double stereo_width = 0.0;
  bool clipped = false;
};

struct MixComparison {
  bool ok = false;
  std::string error;
  MixAnalysis a;
  MixAnalysis b;
  double d_integrated_lufs = 0.0;
  double d_sample_peak_db = 0.0;
  double d_rms_db = 0.0;
  double d_crest_db = 0.0;
  double d_low_energy = 0.0;
  double d_mid_energy = 0.0;
  double d_high_energy = 0.0;
  double d_stereo_width = 0.0;
  double d_stereo_correlation = 0.0;
  std::string intent;
  bool intent_passed = false;
  std::vector<std::string> evidence;
  std::vector<std::string> failures;
};

bool write_wav_file(const std::string& path, const std::vector<float>& interleaved, int channels, int sample_rate);
bool read_wav_file(const std::string& path, MixPcm* out, std::string* error);
MixAnalysis analyze_mix_pcm(const MixPcm& pcm);
MixAnalysis analyze_wav_file(const std::string& path);
MixComparison compare_mix_analysis(const MixAnalysis& a, const MixAnalysis& b, const std::string& intent);
nlohmann::json mix_analysis_json(const MixAnalysis& analysis);
nlohmann::json mix_comparison_json(const MixComparison& comparison);

}  // namespace rpos
