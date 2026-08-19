#include "analysis/mix.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

namespace rpos {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kSilentPeak = 1.0e-5;
constexpr double kMinDb = -120.0;
constexpr int kLufsRate = 48000;
constexpr double kBiggerLufs = 0.8;

double lin_to_db(double lin) {
  if (!(lin > 0.0) || !std::isfinite(lin)) {
    return kMinDb;
  }
  return (std::max)(kMinDb, 20.0 * std::log10(lin));
}

double mean_or_zero(const std::vector<double>& values) {
  if (values.empty()) {
    return 0.0;
  }
  double acc = 0.0;
  for (double value : values) {
    acc += value;
  }
  return acc / static_cast<double>(values.size());
}

double stddev_or_zero(const std::vector<double>& values, double mean) {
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

struct Biquad {
  double b0 = 1.0;
  double b1 = 0.0;
  double b2 = 0.0;
  double a1 = 0.0;
  double a2 = 0.0;
  double z1 = 0.0;
  double z2 = 0.0;

  double process(double x) {
    const double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};

Biquad k_shelf() {
  // ITU-R BS.1770-4 stage 1 at 48 kHz.
  Biquad f;
  f.b0 = 1.53512485958697;
  f.b1 = -2.69169618940638;
  f.b2 = 1.19839281085285;
  f.a1 = -1.69065929318241;
  f.a2 = 0.73248077421585;
  return f;
}

Biquad k_highpass() {
  Biquad f;
  f.b0 = 1.0;
  f.b1 = -2.0;
  f.b2 = 1.0;
  f.a1 = -1.99004745483398;
  f.a2 = 0.99007225036621;
  return f;
}

void resample_linear(const std::vector<float>& in, int in_rate, int channels, int out_rate, std::vector<float>* out) {
  out->clear();
  if (in.empty() || in_rate <= 0 || out_rate <= 0 || channels <= 0) {
    return;
  }
  const int frames = static_cast<int>(in.size() / static_cast<std::size_t>(channels));
  if (frames <= 0) {
    return;
  }
  const double duration = static_cast<double>(frames) / static_cast<double>(in_rate);
  const int out_frames = (std::max)(1, static_cast<int>(std::llround(duration * out_rate)));
  out->assign(static_cast<std::size_t>(out_frames) * static_cast<std::size_t>(channels), 0.0f);
  for (int i = 0; i < out_frames; ++i) {
    const double src = static_cast<double>(i) * static_cast<double>(in_rate) / static_cast<double>(out_rate);
    const int idx = static_cast<int>(src);
    const double frac = src - static_cast<double>(idx);
    const int next = (std::min)(idx + 1, frames - 1);
    const int clamped = (std::min)(idx, frames - 1);
    for (int ch = 0; ch < channels; ++ch) {
      const float a = in[static_cast<std::size_t>(clamped) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(ch)];
      const float b = in[static_cast<std::size_t>(next) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(ch)];
      (*out)[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(ch)] =
          static_cast<float>((1.0 - frac) * a + frac * b);
    }
  }
}

double k_filter_ms(const std::vector<float>& interleaved, int channels, int sample_rate) {
  std::vector<float> work = interleaved;
  int rate = sample_rate;
  if (sample_rate != kLufsRate) {
    resample_linear(interleaved, sample_rate, channels, kLufsRate, &work);
    rate = kLufsRate;
  }
  const int frames = static_cast<int>(work.size() / static_cast<std::size_t>((std::max)(1, channels)));
  if (frames <= 0) {
    return 0.0;
  }
  std::vector<Biquad> shelf(static_cast<std::size_t>((std::max)(1, channels)), k_shelf());
  std::vector<Biquad> hp(static_cast<std::size_t>((std::max)(1, channels)), k_highpass());
  const int block = (std::max)(1, static_cast<int>(std::llround(0.4 * rate)));
  std::vector<double> blocks;
  double block_acc = 0.0;
  int block_n = 0;
  for (int i = 0; i < frames; ++i) {
    double power = 0.0;
    for (int ch = 0; ch < channels; ++ch) {
      const double x = work[static_cast<std::size_t>(i) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(ch)];
      const double y = hp[static_cast<std::size_t>(ch)].process(shelf[static_cast<std::size_t>(ch)].process(x));
      power += y * y;
    }
    power /= static_cast<double>((std::max)(1, channels));
    block_acc += power;
    ++block_n;
    if (block_n >= block) {
      blocks.push_back(block_acc / static_cast<double>(block_n));
      block_acc = 0.0;
      block_n = 0;
    }
  }
  if (blocks.empty() && block_n > 0) {
    blocks.push_back(block_acc / static_cast<double>(block_n));
  }
  auto lufs_of = [](double mean_sq) {
    if (!(mean_sq > 1e-20)) {
      return -70.0;
    }
    return -0.691 + 10.0 * std::log10(mean_sq);
  };
  std::vector<double> gated;
  for (double ms : blocks) {
    if (lufs_of(ms) > -70.0) {
      gated.push_back(ms);
    }
  }
  if (gated.empty()) {
    gated = blocks;
  }
  const double abs_mean = mean_or_zero(gated);
  const double rel_thresh = lufs_of(abs_mean) - 10.0;
  std::vector<double> rel;
  for (double ms : gated) {
    if (lufs_of(ms) > rel_thresh) {
      rel.push_back(ms);
    }
  }
  if (rel.empty()) {
    rel = gated;
  }
  return lufs_of(mean_or_zero(rel));
}

double short_term_lufs(const std::vector<float>& interleaved, int channels, int sample_rate) {
  std::vector<float> work = interleaved;
  int rate = sample_rate;
  if (sample_rate != kLufsRate) {
    resample_linear(interleaved, sample_rate, channels, kLufsRate, &work);
    rate = kLufsRate;
  }
  const int frames = static_cast<int>(work.size() / static_cast<std::size_t>((std::max)(1, channels)));
  const int win = (std::max)(1, 3 * rate);
  if (frames <= 0) {
    return -70.0;
  }
  if (frames < win) {
    MixPcm slice;
    slice.interleaved = work;
    slice.channels = channels;
    slice.sample_rate = rate;
    return k_filter_ms(slice.interleaved, channels, rate);
  }
  std::vector<double> values;
  const int hop = (std::max)(1, rate);
  for (int start = 0; start + win <= frames; start += hop) {
    MixPcm slice;
    slice.channels = channels;
    slice.sample_rate = rate;
    slice.interleaved.assign(
        work.begin() + static_cast<std::ptrdiff_t>(start) * channels,
        work.begin() + static_cast<std::ptrdiff_t>(start + win) * channels);
    values.push_back(k_filter_ms(slice.interleaved, channels, rate));
  }
  if (values.empty()) {
    return k_filter_ms(work, channels, rate);
  }
  return *std::max_element(values.begin(), values.end());
}

uint32_t read_u32(const unsigned char* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t read_u16(const unsigned char* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

void write_u32(std::vector<unsigned char>* out, uint32_t value) {
  out->push_back(static_cast<unsigned char>(value & 0xff));
  out->push_back(static_cast<unsigned char>((value >> 8) & 0xff));
  out->push_back(static_cast<unsigned char>((value >> 16) & 0xff));
  out->push_back(static_cast<unsigned char>((value >> 24) & 0xff));
}

void write_u16(std::vector<unsigned char>* out, uint16_t value) {
  out->push_back(static_cast<unsigned char>(value & 0xff));
  out->push_back(static_cast<unsigned char>((value >> 8) & 0xff));
}

}  // namespace

bool write_wav_file(const std::string& path, const std::vector<float>& interleaved, int channels, int sample_rate) {
  if (path.empty() || interleaved.empty() || channels < 1 || sample_rate < 1) {
    return false;
  }
  const int frames = static_cast<int>(interleaved.size() / static_cast<std::size_t>(channels));
  if (frames <= 0) {
    return false;
  }
  std::vector<unsigned char> bytes;
  bytes.reserve(44 + static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels) * 2);
  bytes.insert(bytes.end(), {'R', 'I', 'F', 'F'});
  write_u32(&bytes, 0);
  bytes.insert(bytes.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
  write_u32(&bytes, 16);
  write_u16(&bytes, 1);
  write_u16(&bytes, static_cast<uint16_t>(channels));
  write_u32(&bytes, static_cast<uint32_t>(sample_rate));
  write_u32(&bytes, static_cast<uint32_t>(sample_rate * channels * 2));
  write_u16(&bytes, static_cast<uint16_t>(channels * 2));
  write_u16(&bytes, 16);
  bytes.insert(bytes.end(), {'d', 'a', 't', 'a'});
  write_u32(&bytes, static_cast<uint32_t>(frames * channels * 2));
  for (int i = 0; i < frames * channels; ++i) {
    double v = interleaved[static_cast<std::size_t>(i)];
    v = (std::max)(-1.0, (std::min)(1.0, v));
    const int s = static_cast<int>(std::llround(v * 32767.0));
    write_u16(&bytes, static_cast<uint16_t>(s & 0xffff));
  }
  const uint32_t riff_size = static_cast<uint32_t>(bytes.size() - 8);
  bytes[4] = static_cast<unsigned char>(riff_size & 0xff);
  bytes[5] = static_cast<unsigned char>((riff_size >> 8) & 0xff);
  bytes[6] = static_cast<unsigned char>((riff_size >> 16) & 0xff);
  bytes[7] = static_cast<unsigned char>((riff_size >> 24) & 0xff);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return static_cast<bool>(out);
}

bool read_wav_file(const std::string& path, MixPcm* out, std::string* error) {
  if (!out) {
    return false;
  }
  out->interleaved.clear();
  out->channels = 0;
  out->sample_rate = 0;
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error) {
      *error = "could not open WAV file";
    }
    return false;
  }
  std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (data.size() < 44 || std::memcmp(data.data(), "RIFF", 4) != 0 || std::memcmp(data.data() + 8, "WAVE", 4) != 0) {
    if (error) {
      *error = "not a RIFF/WAVE file";
    }
    return false;
  }
  std::size_t pos = 12;
  int format = 0;
  int channels = 0;
  int sample_rate = 0;
  int bits = 0;
  const unsigned char* pcm = nullptr;
  std::size_t pcm_bytes = 0;
  while (pos + 8 <= data.size()) {
    char id[5] = {0};
    std::memcpy(id, data.data() + pos, 4);
    const uint32_t size = read_u32(data.data() + pos + 4);
    const std::size_t payload = pos + 8;
    if (payload + size > data.size()) {
      break;
    }
    if (std::strcmp(id, "fmt ") == 0 && size >= 16) {
      format = read_u16(data.data() + payload);
      channels = read_u16(data.data() + payload + 2);
      sample_rate = static_cast<int>(read_u32(data.data() + payload + 4));
      bits = read_u16(data.data() + payload + 14);
      if (format == 0xFFFE && size >= 40) {
        format = read_u16(data.data() + payload + 24);
      }
    } else if (std::strcmp(id, "data") == 0) {
      pcm = data.data() + payload;
      pcm_bytes = size;
    }
    pos = payload + size + (size % 2);
  }
  if (!pcm || channels < 1 || channels > 2 || sample_rate < 1 || bits < 8) {
    if (error) {
      *error = "unsupported or incomplete WAV format";
    }
    return false;
  }
  const int bytes_per = bits / 8;
  if (bytes_per < 1 || pcm_bytes < static_cast<std::size_t>(bytes_per * channels)) {
    if (error) {
      *error = "WAV data chunk is empty";
    }
    return false;
  }
  const int frames = static_cast<int>(pcm_bytes / static_cast<std::size_t>(bytes_per * channels));
  out->channels = channels;
  out->sample_rate = sample_rate;
  out->interleaved.resize(static_cast<std::size_t>(frames) * static_cast<std::size_t>(channels));
  for (int i = 0; i < frames; ++i) {
    for (int ch = 0; ch < channels; ++ch) {
      const unsigned char* s = pcm + static_cast<std::size_t>((i * channels + ch) * bytes_per);
      float sample = 0.0f;
      if (format == 3 && bits == 32) {
        static_assert(sizeof(float) == 4, "float");
        std::memcpy(&sample, s, 4);
      } else if (bits == 16) {
        const int16_t v = static_cast<int16_t>(read_u16(s));
        sample = static_cast<float>(v) / 32768.0f;
      } else if (bits == 24) {
        int32_t v = static_cast<int32_t>(s[0] | (s[1] << 8) | (s[2] << 16));
        if (v & 0x800000) {
          v |= ~0xFFFFFF;
        }
        sample = static_cast<float>(v) / 8388608.0f;
      } else if (bits == 32 && format == 1) {
        const int32_t v = static_cast<int32_t>(read_u32(s));
        sample = static_cast<float>(v) / 2147483648.0f;
      } else {
        if (error) {
          *error = "unsupported WAV bit depth";
        }
        return false;
      }
      out->interleaved[static_cast<std::size_t>(i * channels + ch)] = sample;
    }
  }
  return true;
}

MixAnalysis analyze_mix_pcm(const MixPcm& pcm) {
  MixAnalysis out;
  out.sample_rate = pcm.sample_rate;
  out.channels = pcm.channels;
  if (pcm.interleaved.empty() || pcm.channels < 1 || pcm.sample_rate < 1) {
    out.error = "empty PCM";
    out.silent = true;
    return out;
  }
  const int ch = pcm.channels;
  const int frames = static_cast<int>(pcm.interleaved.size() / static_cast<std::size_t>(ch));
  out.frames = frames;
  out.duration_seconds = static_cast<double>(frames) / static_cast<double>(pcm.sample_rate);
  double peak = 0.0;
  double energy = 0.0;
  double corr_acc = 0.0;
  double left_e = 0.0;
  double right_e = 0.0;
  double mid_e = 0.0;
  double side_e = 0.0;
  double low_e = 0.0;
  double band_e = 0.0;
  double high_e = 0.0;
  const double a_low = 1.0 - std::exp(-2.0 * kPi * 200.0 / pcm.sample_rate);
  const double a_high = 1.0 - std::exp(-2.0 * kPi * 4000.0 / pcm.sample_rate);
  double lp200 = 0.0;
  double lp4k = 0.0;
  bool clipped = false;
  for (int i = 0; i < frames; ++i) {
    const float l = pcm.interleaved[static_cast<std::size_t>(i * ch)];
    const float r = ch > 1 ? pcm.interleaved[static_cast<std::size_t>(i * ch + 1)] : l;
    const double left = l;
    const double right = r;
    peak = (std::max)(peak, std::fabs(left));
    peak = (std::max)(peak, std::fabs(right));
    if (std::fabs(left) >= 0.999 || std::fabs(right) >= 0.999) {
      clipped = true;
    }
    energy += 0.5 * (left * left + right * right);
    left_e += left * left;
    right_e += right * right;
    corr_acc += left * right;
    const double mid = 0.5 * (left + right);
    const double side = 0.5 * (left - right);
    mid_e += mid * mid;
    side_e += side * side;
    const double mono = mid;
    lp200 += a_low * (mono - lp200);
    lp4k += a_high * (mono - lp4k);
    const double low = lp200;
    const double high = mono - lp4k;
    const double band = lp4k - lp200;
    low_e += low * low;
    high_e += high * high;
    band_e += band * band;
  }
  out.sample_peak = peak;
  out.sample_peak_db = lin_to_db(peak);
  // 4x linear upsample is an estimate, not a BS.1770 true-peak filter.
  double true_peak = peak;
  for (int i = 0; i + 1 < frames; ++i) {
    const float l0 = pcm.interleaved[static_cast<std::size_t>(i * ch)];
    const float l1 = pcm.interleaved[static_cast<std::size_t>((i + 1) * ch)];
    const float r0 = ch > 1 ? pcm.interleaved[static_cast<std::size_t>(i * ch + 1)] : l0;
    const float r1 = ch > 1 ? pcm.interleaved[static_cast<std::size_t>((i + 1) * ch + 1)] : l1;
    for (int t = 1; t < 4; ++t) {
      const double f = static_cast<double>(t) / 4.0;
      true_peak = (std::max)(true_peak, std::fabs((1.0 - f) * l0 + f * l1));
      true_peak = (std::max)(true_peak, std::fabs((1.0 - f) * r0 + f * r1));
    }
  }
  out.true_peak = true_peak;
  out.true_peak_db = lin_to_db(true_peak);
  out.clipped = clipped || true_peak >= 1.0;
  const double denom = static_cast<double>((std::max)(1, frames));
  out.rms = std::sqrt(energy / denom);
  out.rms_db = lin_to_db(out.rms);
  out.crest_db = out.sample_peak_db - out.rms_db;
  const double band_sum = low_e + band_e + high_e + 1e-20;
  out.low_energy = low_e / band_sum;
  out.mid_energy = band_e / band_sum;
  out.high_energy = high_e / band_sum;
  const double left_rms = std::sqrt(left_e / denom);
  const double right_rms = std::sqrt(right_e / denom);
  if (left_rms > 1e-12 && right_rms > 1e-12) {
    out.stereo_correlation = (corr_acc / denom) / (left_rms * right_rms);
    out.stereo_correlation = (std::max)(-1.0, (std::min)(1.0, out.stereo_correlation));
  }
  const double mid_rms = std::sqrt(mid_e / denom);
  const double side_rms = std::sqrt(side_e / denom);
  out.stereo_width = mid_rms > 1e-12 ? side_rms / mid_rms : 0.0;
  out.silent = peak < kSilentPeak;
  if (out.silent) {
    out.error = "render is silent";
    return out;
  }
  out.integrated_lufs = k_filter_ms(pcm.interleaved, ch, pcm.sample_rate);
  out.short_term_lufs = short_term_lufs(pcm.interleaved, ch, pcm.sample_rate);
  {
    std::vector<float> work;
    int rate = pcm.sample_rate;
    if (pcm.sample_rate != kLufsRate) {
      resample_linear(pcm.interleaved, pcm.sample_rate, ch, kLufsRate, &work);
      rate = kLufsRate;
    } else {
      work = pcm.interleaved;
    }
    const int st_frames = static_cast<int>(work.size() / static_cast<std::size_t>(ch));
    const int win = (std::max)(1, 3 * rate);
    const int hop = (std::max)(1, rate);
    std::vector<double> st;
    if (st_frames >= win) {
      for (int start = 0; start + win <= st_frames; start += hop) {
        MixPcm slice;
        slice.channels = ch;
        slice.sample_rate = rate;
        slice.interleaved.assign(work.begin() + static_cast<std::ptrdiff_t>(start) * ch,
                                 work.begin() + static_cast<std::ptrdiff_t>(start + win) * ch);
        st.push_back(k_filter_ms(slice.interleaved, ch, rate));
      }
    }
    out.loudness_range_lu = stddev_or_zero(st, mean_or_zero(st));
  }
  out.ok = true;
  return out;
}

MixAnalysis analyze_wav_file(const std::string& path) {
  MixPcm pcm;
  std::string error;
  MixAnalysis out;
  out.path = path;
  if (!read_wav_file(path, &pcm, &error)) {
    out.error = error.empty() ? "could not read WAV" : error;
    return out;
  }
  out = analyze_mix_pcm(pcm);
  out.path = path;
  return out;
}

MixComparison compare_mix_analysis(const MixAnalysis& a, const MixAnalysis& b, const std::string& intent) {
  MixComparison cmp;
  cmp.a = a;
  cmp.b = b;
  cmp.intent = intent;
  if (!a.ok || !b.ok) {
    cmp.error = !a.ok ? (a.error.empty() ? "left analysis failed" : a.error)
                      : (b.error.empty() ? "right analysis failed" : b.error);
    cmp.failures.push_back(cmp.error);
    return cmp;
  }
  cmp.d_integrated_lufs = b.integrated_lufs - a.integrated_lufs;
  cmp.d_sample_peak_db = b.sample_peak_db - a.sample_peak_db;
  cmp.d_rms_db = b.rms_db - a.rms_db;
  cmp.d_crest_db = b.crest_db - a.crest_db;
  cmp.d_low_energy = b.low_energy - a.low_energy;
  cmp.d_mid_energy = b.mid_energy - a.mid_energy;
  cmp.d_high_energy = b.high_energy - a.high_energy;
  cmp.d_stereo_width = b.stereo_width - a.stereo_width;
  cmp.d_stereo_correlation = b.stereo_correlation - a.stereo_correlation;
  cmp.ok = true;
  if (intent == "bigger") {
    const bool louder = cmp.d_integrated_lufs >= kBiggerLufs || cmp.d_rms_db >= kBiggerLufs;
    const bool quieter = cmp.d_integrated_lufs <= -0.3 && cmp.d_rms_db <= -0.3;
    if (louder) {
      std::ostringstream line;
      line << "B is louder than A by " << (cmp.d_integrated_lufs >= cmp.d_rms_db ? cmp.d_integrated_lufs : cmp.d_rms_db)
           << " LU/dB";
      cmp.evidence.push_back(line.str());
      if (cmp.d_high_energy > 0.02) {
        cmp.evidence.push_back("B has more high-band energy");
      }
      if (cmp.d_stereo_width > 0.02) {
        cmp.evidence.push_back("B is wider");
      }
      cmp.intent_passed = true;
    } else if (quieter) {
      cmp.failures.push_back("B is not bigger: it is quieter than A");
      cmp.intent_passed = false;
    } else {
      cmp.failures.push_back("B is not measurably bigger than A (loudness/energy delta below 0.8 LU)");
      cmp.intent_passed = false;
    }
  }
  return cmp;
}

nlohmann::json mix_analysis_json(const MixAnalysis& analysis) {
  return {
      {"ok", analysis.ok},
      {"silent", analysis.silent},
      {"error", analysis.error},
      {"path", analysis.path},
      {"sampleRate", analysis.sample_rate},
      {"channels", analysis.channels},
      {"frames", analysis.frames},
      {"durationSeconds", analysis.duration_seconds},
      {"loudness",
       {{"integratedLufs", analysis.integrated_lufs},
        {"shortTermLufs", analysis.short_term_lufs},
        {"loudnessRangeLu", analysis.loudness_range_lu}}},
      {"peak",
       {{"sample", analysis.sample_peak},
        {"sampleDb", analysis.sample_peak_db},
        {"truePeak", analysis.true_peak},
        {"truePeakDb", analysis.true_peak_db},
        {"clipped", analysis.clipped}}},
      {"dynamics",
       {{"rms", analysis.rms}, {"rmsDb", analysis.rms_db}, {"crestDb", analysis.crest_db}}},
      {"spectrum", {{"low", analysis.low_energy}, {"mid", analysis.mid_energy}, {"high", analysis.high_energy}}},
      {"stereo", {{"correlation", analysis.stereo_correlation}, {"width", analysis.stereo_width}}},
  };
}

nlohmann::json mix_comparison_json(const MixComparison& comparison) {
  nlohmann::json evidence = nlohmann::json::array();
  for (const std::string& row : comparison.evidence) {
    evidence.push_back(row);
  }
  nlohmann::json failures = nlohmann::json::array();
  for (const std::string& row : comparison.failures) {
    failures.push_back(row);
  }
  return {
      {"ok", comparison.ok},
      {"error", comparison.error},
      {"a", mix_analysis_json(comparison.a)},
      {"b", mix_analysis_json(comparison.b)},
      {"before", mix_analysis_json(comparison.a)},
      {"after", mix_analysis_json(comparison.b)},
      {"delta",
       {{"integratedLufs", comparison.d_integrated_lufs},
        {"samplePeakDb", comparison.d_sample_peak_db},
        {"rmsDb", comparison.d_rms_db},
        {"crestDb", comparison.d_crest_db},
        {"spectrum",
         {{"low", comparison.d_low_energy}, {"mid", comparison.d_mid_energy}, {"high", comparison.d_high_energy}}},
        {"stereo", {{"width", comparison.d_stereo_width}, {"correlation", comparison.d_stereo_correlation}}}}},
      {"intent", comparison.intent},
      {"intentPassed", comparison.intent_passed},
      {"evidence", std::move(evidence)},
      {"failures", std::move(failures)},
  };
}

}  // namespace rpos
