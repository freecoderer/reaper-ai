#include "analysis/mix.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

namespace {

bool close(double actual, double expected, double tol) {
  return std::fabs(actual - expected) <= tol;
}

std::vector<float> stereo_sine(int sample_rate, double seconds, double amplitude, double hz) {
  const int frames = static_cast<int>(std::llround(seconds * sample_rate));
  std::vector<float> out(static_cast<std::size_t>(frames) * 2, 0.0f);
  const double w = 2.0 * 3.14159265358979323846 * hz / sample_rate;
  for (int i = 0; i < frames; ++i) {
    const float s = static_cast<float>(amplitude * std::sin(w * i));
    out[static_cast<std::size_t>(i) * 2] = s;
    out[static_cast<std::size_t>(i) * 2 + 1] = s * 0.85f;
  }
  return out;
}

}  // namespace

int main() {
  const int sr = 48000;
  const auto quiet = stereo_sine(sr, 2.0, 0.1, 1000.0);
  const auto loud = stereo_sine(sr, 2.0, 0.4, 1000.0);
  rpos::MixPcm quiet_pcm{quiet, 2, sr};
  rpos::MixPcm loud_pcm{loud, 2, sr};
  const rpos::MixAnalysis a = rpos::analyze_mix_pcm(quiet_pcm);
  const rpos::MixAnalysis b = rpos::analyze_mix_pcm(loud_pcm);
  CHECK(a.ok);
  CHECK(b.ok);
  CHECK(!a.silent);
  CHECK(a.sample_peak > 0.05 && a.sample_peak < 0.15);
  CHECK(b.sample_peak > a.sample_peak);
  CHECK(b.integrated_lufs > a.integrated_lufs + 6.0);
  CHECK(b.rms > a.rms);
  CHECK(a.low_energy + a.mid_energy + a.high_energy > 0.99);
  CHECK(a.mid_energy > a.low_energy);

  const rpos::MixComparison bigger = rpos::compare_mix_analysis(a, b, "bigger");
  CHECK(bigger.ok);
  CHECK(bigger.intent_passed);
  CHECK(!bigger.evidence.empty());
  const rpos::MixComparison smaller = rpos::compare_mix_analysis(b, a, "bigger");
  CHECK(smaller.ok);
  CHECK(!smaller.intent_passed);
  CHECK(!smaller.failures.empty());

  rpos::MixPcm silence;
  silence.channels = 2;
  silence.sample_rate = sr;
  silence.interleaved.assign(static_cast<std::size_t>(sr) * 2, 0.0f);
  const rpos::MixAnalysis silent = rpos::analyze_mix_pcm(silence);
  CHECK(!silent.ok);
  CHECK(silent.silent);
  const rpos::MixComparison bad = rpos::compare_mix_analysis(silent, b, "bigger");
  CHECK(!bad.ok);
  CHECK(!bad.intent_passed);

  const auto tmp = (std::filesystem::temp_directory_path() / "reaper-ai-mix-test.wav").string();
  CHECK(rpos::write_wav_file(tmp, quiet, 2, sr));
  const rpos::MixAnalysis from_file = rpos::analyze_wav_file(tmp);
  CHECK(from_file.ok);
  CHECK(close(from_file.sample_peak, a.sample_peak, 0.02));
  std::filesystem::remove(tmp);

  const nlohmann::json json = rpos::mix_comparison_json(bigger);
  CHECK(json.at("ok").get<bool>());
  CHECK(json.at("intentPassed").get<bool>());
  CHECK(json.at("delta").at("integratedLufs").get<double>() > 6.0);

  std::printf("PASS: mix analysis unit tests\n");
  return 0;
}
