#include "analysis/harmony.h"

#include "music/pitch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rpos {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMinSegmentSeconds = 0.08;

constexpr double kMajorProfile[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
constexpr double kMinorProfile[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

int wrap_pc(int pc) {
  int value = pc % 12;
  if (value < 0) {
    value += 12;
  }
  return value;
}

bool prefer_flats_pc(int pc) {
  const int wrapped = wrap_pc(pc);
  return wrapped == 1 || wrapped == 3 || wrapped == 5 || wrapped == 8 || wrapped == 10;
}

std::string symbol_for(int root_pc, const std::string& quality, bool flats) {
  const std::string root = pitch_class_name(root_pc, flats);
  if (quality == "minor") {
    return root + "m";
  }
  if (quality == "dominant7") {
    return root + "7";
  }
  if (quality == "minor7") {
    return root + "m7";
  }
  if (quality == "major7") {
    return root + "maj7";
  }
  if (quality == "diminished") {
    return root + "dim";
  }
  if (quality == "augmented") {
    return root + "aug";
  }
  if (quality == "sus2") {
    return root + "sus2";
  }
  if (quality == "sus4") {
    return root + "sus4";
  }
  return root;
}

double cosine_12(const double a[12], const double b[12]) {
  double dot = 0.0;
  double na = 0.0;
  double nb = 0.0;
  for (int i = 0; i < 12; ++i) {
    dot += a[i] * b[i];
    na += a[i] * a[i];
    nb += b[i] * b[i];
  }
  if (na < 1e-12 || nb < 1e-12) {
    return 0.0;
  }
  return dot / std::sqrt(na * nb);
}

void detect_key(const double histogram[12], int* key_pc, std::string* mode, double* confidence) {
  double best = -1.0;
  int best_pc = 0;
  bool minor = false;
  for (int tonic = 0; tonic < 12; ++tonic) {
    double rotated_major[12];
    double rotated_minor[12];
    for (int i = 0; i < 12; ++i) {
      rotated_major[i] = kMajorProfile[(i - tonic + 12) % 12];
      rotated_minor[i] = kMinorProfile[(i - tonic + 12) % 12];
    }
    const double major_score = cosine_12(histogram, rotated_major);
    const double minor_score = cosine_12(histogram, rotated_minor);
    if (major_score > best) {
      best = major_score;
      best_pc = tonic;
      minor = false;
    }
    if (minor_score > best) {
      best = minor_score;
      best_pc = tonic;
      minor = true;
    }
  }
  if (key_pc) {
    *key_pc = best_pc;
  }
  if (mode) {
    *mode = minor ? "minor" : "major";
  }
  if (confidence) {
    *confidence = std::clamp(best, 0.0, 1.0);
  }
}

struct ChordTemplate {
  const char* quality;
  std::array<int, 4> intervals;
  int count;
};

const ChordTemplate kTemplates[] = {
    {"major", {0, 4, 7, 0}, 3},
    {"minor", {0, 3, 7, 0}, 3},
    {"dominant7", {0, 4, 7, 10}, 4},
    {"minor7", {0, 3, 7, 10}, 4},
    {"major7", {0, 4, 7, 11}, 4},
    {"diminished", {0, 3, 6, 0}, 3},
    {"augmented", {0, 4, 8, 0}, 3},
    {"sus4", {0, 5, 7, 0}, 3},
    {"sus2", {0, 2, 7, 0}, 3},
};

bool in_template(const ChordTemplate& templ, int interval) {
  for (int i = 0; i < templ.count; ++i) {
    if (templ.intervals[static_cast<std::size_t>(i)] == interval) {
      return true;
    }
  }
  return false;
}

struct MatchedChord {
  int root_pc = 0;
  std::string quality = "major";
  double score = 0.0;
  std::vector<int> pitch_classes;
};

MatchedChord match_chord(const double energy[12], int bass_pc) {
  MatchedChord best;
  best.score = -1e9;
  double energy_sum = 0.0;
  int active = 0;
  int peak_pc = 0;
  double peak = -1.0;
  for (int pc = 0; pc < 12; ++pc) {
    energy_sum += energy[pc];
    if (energy[pc] > 1e-6) {
      ++active;
    }
    if (energy[pc] > peak) {
      peak = energy[pc];
      peak_pc = pc;
    }
  }
  if (energy_sum < 1e-9) {
    best.root_pc = bass_pc >= 0 ? wrap_pc(bass_pc) : 0;
    best.quality = "major";
    best.score = 0.0;
    best.pitch_classes = {best.root_pc};
    return best;
  }

  if (active <= 1) {
    best.root_pc = peak_pc;
    best.quality = "major";
    best.score = 0.45;
    best.pitch_classes = {best.root_pc};
    return best;
  }

  for (int root = 0; root < 12; ++root) {
    for (const ChordTemplate& templ : kTemplates) {
      double covered = 0.0;
      double extra = 0.0;
      int missing = 0;
      bool seventh_present = false;
      for (int pc = 0; pc < 12; ++pc) {
        const int interval = wrap_pc(pc - root);
        const bool chord_tone = in_template(templ, interval);
        if (chord_tone) {
          if (energy[pc] > 1e-6) {
            covered += energy[pc];
            if (interval == 10 || interval == 11) {
              seventh_present = true;
            }
          } else {
            ++missing;
          }
        } else {
          extra += energy[pc];
        }
      }
      double score = (covered / energy_sum) - 0.45 * (extra / energy_sum) -
                     0.12 * static_cast<double>(missing) / static_cast<double>(templ.count);
      if (bass_pc >= 0 && wrap_pc(bass_pc) == root) {
        score += 0.22;
      }
      if (templ.count == 4 && !seventh_present) {
        score -= 0.35;
      }
      if (score > best.score) {
        best.score = score;
        best.root_pc = root;
        best.quality = templ.quality;
        best.pitch_classes.clear();
        for (int i = 0; i < templ.count; ++i) {
          best.pitch_classes.push_back(wrap_pc(root + templ.intervals[static_cast<std::size_t>(i)]));
        }
      }
    }
  }

  if (best.score < 0.12) {
    best.root_pc = bass_pc >= 0 ? wrap_pc(bass_pc) : peak_pc;
    best.quality = "major";
    best.score = 0.35;
    best.pitch_classes = {best.root_pc};
  }

  if (active == 2) {
    std::vector<int> pcs;
    for (int pc = 0; pc < 12; ++pc) {
      if (energy[pc] > 1e-6) {
        pcs.push_back(pc);
      }
    }
    if (pcs.size() == 2) {
      const int interval = wrap_pc(pcs[1] - pcs[0]);
      if (interval == 7 || interval == 5) {
        best.root_pc = interval == 7 ? pcs[0] : pcs[1];
        best.quality = "major";
        best.score = std::max(best.score, 0.55);
        best.pitch_classes = {best.root_pc, wrap_pc(best.root_pc + 7)};
      }
    }
  }

  best.score = std::clamp(best.score, 0.0, 1.0);
  return best;
}

AnalysisChordEvent make_chord_event(double start, double length, const MatchedChord& matched, bool flats,
                                    double confidence_scale) {
  AnalysisChordEvent event;
  event.start_seconds = start;
  event.length_seconds = length;
  event.root_pc = matched.root_pc;
  event.root_name = pitch_class_name(matched.root_pc, flats);
  event.quality = matched.quality;
  event.symbol = symbol_for(matched.root_pc, matched.quality, flats);
  event.confidence = std::clamp(matched.score * confidence_scale, 0.0, 1.0);
  event.pitch_classes = matched.pitch_classes;
  return event;
}

void merge_chords(std::vector<AnalysisChordEvent>* chords) {
  if (!chords || chords->size() < 2) {
    return;
  }
  std::vector<AnalysisChordEvent> merged;
  merged.push_back(chords->front());
  for (std::size_t i = 1; i < chords->size(); ++i) {
    AnalysisChordEvent& prev = merged.back();
    const AnalysisChordEvent& cur = (*chords)[i];
    const bool same = prev.root_pc == cur.root_pc && prev.quality == cur.quality;
    const double gap = cur.start_seconds - (prev.start_seconds + prev.length_seconds);
    if (same && gap <= 0.06) {
      prev.length_seconds = (cur.start_seconds + cur.length_seconds) - prev.start_seconds;
      prev.confidence = std::max(prev.confidence, cur.confidence);
    } else if (cur.length_seconds < kMinSegmentSeconds && prev.length_seconds >= kMinSegmentSeconds) {
      prev.length_seconds = (cur.start_seconds + cur.length_seconds) - prev.start_seconds;
    } else {
      merged.push_back(cur);
    }
  }
  *chords = std::move(merged);
}

void apply_key(SourceAnalysisResult* result, const double histogram[12], double confidence_scale) {
  int key_pc = 0;
  std::string mode = "major";
  double confidence = 0.0;
  detect_key(histogram, &key_pc, &mode, &confidence);
  result->harmony.key_pc = key_pc;
  result->harmony.mode = mode;
  result->harmony.key_confidence = std::clamp(confidence * confidence_scale, 0.0, 1.0);
  result->harmony.key_root = pitch_class_name(key_pc, prefer_flats_pc(key_pc));
}

void ensure_fallback_chord(SourceAnalysisResult* result, double confidence) {
  if (!result->harmony.chords.empty()) {
    return;
  }
  AnalysisChordEvent event;
  event.start_seconds = result->start_seconds;
  event.length_seconds = result->length_seconds > 0.0 ? result->length_seconds : 1.0;
  event.root_pc = result->harmony.key_pc;
  event.root_name = result->harmony.key_root.empty() ? "C" : result->harmony.key_root;
  event.quality = result->harmony.mode == "minor" ? "minor" : "major";
  event.symbol = symbol_for(event.root_pc, event.quality, prefer_flats_pc(event.root_pc));
  event.confidence = confidence;
  event.pitch_classes = {event.root_pc, wrap_pc(event.root_pc + (event.quality == "minor" ? 3 : 4)),
                         wrap_pc(event.root_pc + 7)};
  result->harmony.chords.push_back(std::move(event));
}

double midi_hz(int midi) {
  return 440.0 * std::pow(2.0, (static_cast<double>(midi) - 69.0) / 12.0);
}

double goertzel_power(const float* samples, int n, double freq, int sample_rate) {
  if (!samples || n <= 2 || freq <= 0.0 || sample_rate <= 0) {
    return 0.0;
  }
  const double k = std::round(static_cast<double>(n) * freq / static_cast<double>(sample_rate));
  const double omega = 2.0 * kPi * k / static_cast<double>(n);
  const double coeff = 2.0 * std::cos(omega);
  double s0 = 0.0;
  double s1 = 0.0;
  double s2 = 0.0;
  for (int i = 0; i < n; ++i) {
    const double hann = 0.5 * (1.0 - std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n - 1)));
    s0 = static_cast<double>(samples[i]) * hann + coeff * s1 - s2;
    s2 = s1;
    s1 = s0;
  }
  return s1 * s1 + s2 * s2 - coeff * s1 * s2;
}

}  // namespace

void fill_harmony_from_midi(SourceAnalysisResult* result) {
  if (!result) {
    return;
  }
  result->harmony = AnalysisHarmony{};
  double histogram[12] = {};
  if (result->notes.empty()) {
    apply_key(result, histogram, 0.15);
    result->harmony.key_confidence = 0.15;
    ensure_fallback_chord(result, 0.15);
    return;
  }

  std::vector<double> bounds;
  const double start = result->start_seconds;
  const double end = result->start_seconds + std::max(result->length_seconds, 0.0);
  bounds.push_back(start);
  if (end > start) {
    bounds.push_back(end);
  }
  for (const MidiSourceEvent& note : result->notes) {
    const double note_start = std::clamp(note.start_seconds, start, end > start ? end : note.start_seconds);
    const double note_end = std::clamp(note.start_seconds + std::max(note.length_seconds, 0.05), note_start,
                                       end > start ? end : note_start + 0.05);
    bounds.push_back(note_start);
    bounds.push_back(note_end);
    const double weight = std::clamp(note.velocity / 127.0, 0.05, 1.0) * std::max(note.length_seconds, 0.05);
    histogram[pitch_class_from_midi(note.pitch)] += weight;
  }
  std::sort(bounds.begin(), bounds.end());
  bounds.erase(std::unique(bounds.begin(), bounds.end(),
                           [](double a, double b) { return std::fabs(a - b) < 1e-4; }),
               bounds.end());

  apply_key(result, histogram, 1.0);
  if (result->harmony.key_confidence < 0.35) {
    result->harmony.key_confidence = 0.35;
  }
  const bool flats = prefer_flats_pc(result->harmony.key_pc);

  for (std::size_t i = 0; i + 1 < bounds.size(); ++i) {
    const double t0 = bounds[i];
    const double t1 = bounds[i + 1];
    if (t1 - t0 < 1e-4) {
      continue;
    }
    double energy[12] = {};
    int bass_pitch = -1;
    bool any = false;
    for (const MidiSourceEvent& note : result->notes) {
      const double note_end = note.start_seconds + std::max(note.length_seconds, 0.05);
      if (note.start_seconds <= t0 + 1e-4 && note_end > t0 + 1e-4) {
        any = true;
        energy[pitch_class_from_midi(note.pitch)] += std::clamp(note.velocity / 127.0, 0.05, 1.0);
        if (bass_pitch < 0 || note.pitch < bass_pitch) {
          bass_pitch = note.pitch;
        }
      }
    }
    if (!any) {
      continue;
    }
    const MatchedChord matched = match_chord(energy, bass_pitch >= 0 ? pitch_class_from_midi(bass_pitch) : -1);
    result->harmony.chords.push_back(make_chord_event(t0, t1 - t0, matched, flats, 1.0));
  }
  merge_chords(&result->harmony.chords);
  ensure_fallback_chord(result, 0.35);
  if (!result->harmony.chords.empty()) {
    const AnalysisChordEvent& first = result->harmony.chords.front();
    const int interval = wrap_pc(result->harmony.key_pc - first.root_pc);
    if (interval == 7 && first.quality == "major" && first.confidence >= 0.45) {
      result->harmony.key_pc = first.root_pc;
      result->harmony.mode = "major";
      result->harmony.key_root = pitch_class_name(first.root_pc, prefer_flats_pc(first.root_pc));
    }
  }
}

void fill_harmony_from_audio(const float* samples, int sample_count, int sample_rate,
                             SourceAnalysisResult* result) {
  if (!result) {
    return;
  }
  result->harmony = AnalysisHarmony{};
  double histogram[12] = {};
  if (!samples || sample_count <= 0 || sample_rate < 8000) {
    apply_key(result, histogram, 0.15);
    result->harmony.key_confidence = 0.15;
    ensure_fallback_chord(result, 0.15);
    return;
  }

  const int win = std::max(2048, sample_rate / 8);
  const int hop = std::max(1, sample_rate / 20);
  std::vector<std::array<double, 12>> frames;
  frames.reserve(static_cast<std::size_t>(sample_count / hop) + 1);
  const double hop_s = static_cast<double>(hop) / static_cast<double>(sample_rate);

  for (int offset = 0; offset + win <= sample_count; offset += hop) {
    std::array<double, 12> chroma{};
    for (int midi = 36; midi <= 84; ++midi) {
      const double power = goertzel_power(samples + offset, win, midi_hz(midi), sample_rate);
      chroma[static_cast<std::size_t>(wrap_pc(midi))] += std::max(power, 0.0);
    }
    double sum = 0.0;
    for (double value : chroma) {
      sum += value;
    }
    if (sum > 1e-12) {
      for (double& value : chroma) {
        value /= sum;
      }
    }
    frames.push_back(chroma);
    for (int pc = 0; pc < 12; ++pc) {
      histogram[pc] += chroma[static_cast<std::size_t>(pc)];
    }
  }

  apply_key(result, histogram, 0.75);
  result->harmony.key_confidence = std::min(result->harmony.key_confidence, 0.75);
  const bool flats = prefer_flats_pc(result->harmony.key_pc);

  std::vector<double> window_starts;
  if (!result->beat_seconds.empty()) {
    window_starts = result->beat_seconds;
  } else {
    const double step = result->bpm > 1.0 ? 60.0 / result->bpm : 0.5;
    const double end = result->start_seconds + result->length_seconds;
    for (double t = result->start_seconds; t < end - 1e-4; t += step) {
      window_starts.push_back(t);
    }
  }
  if (window_starts.empty()) {
    window_starts.push_back(result->start_seconds);
  }

  const double item_end = result->start_seconds + std::max(result->length_seconds, hop_s);
  for (std::size_t i = 0; i < window_starts.size(); ++i) {
    const double t0 = window_starts[i];
    const double t1 = i + 1 < window_starts.size() ? window_starts[i + 1] : item_end;
    if (t1 <= t0) {
      continue;
    }
    const int frame0 = std::clamp(static_cast<int>(std::floor((t0 - result->start_seconds) / hop_s)), 0,
                                  static_cast<int>(frames.size()));
    const int frame1 = std::clamp(static_cast<int>(std::ceil((t1 - result->start_seconds) / hop_s)), frame0 + 1,
                                  static_cast<int>(frames.size()));
    if (frame0 >= static_cast<int>(frames.size())) {
      continue;
    }
    double energy[12] = {};
    int count = 0;
    for (int f = frame0; f < frame1 && f < static_cast<int>(frames.size()); ++f) {
      for (int pc = 0; pc < 12; ++pc) {
        energy[pc] += frames[static_cast<std::size_t>(f)][static_cast<std::size_t>(pc)];
      }
      ++count;
    }
    if (count <= 0) {
      continue;
    }
    double sum = 0.0;
    for (double value : energy) {
      sum += value;
    }
    if (sum < 1e-9) {
      continue;
    }
    const MatchedChord matched = match_chord(energy, -1);
    result->harmony.chords.push_back(make_chord_event(t0, t1 - t0, matched, flats, 0.7));
  }
  merge_chords(&result->harmony.chords);
  if (result->harmony.key_confidence < 0.2) {
    result->harmony.key_confidence = 0.2;
  }
  ensure_fallback_chord(result, std::min(result->harmony.key_confidence, 0.35));
}

}  // namespace rpos
