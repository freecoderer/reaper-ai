#include "music/chord.h"

#include "music/pitch.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <string>

namespace rpos {
namespace {

struct RomanSpec {
  int accidental = 0;
  int degree = 0;
  bool uppercase = true;
  std::string suffix;
};

std::string quality_slug(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (unsigned char ch : raw) {
    if (std::isalnum(ch) || ch == '+' || ch == '#') {
      out.push_back(static_cast<char>(std::tolower(ch)));
    }
  }
  return out;
}

int wrap_pc(int pc) {
  int value = pc % 12;
  if (value < 0) {
    value += 12;
  }
  return value;
}

std::optional<int> match_roman(const std::string& upper, std::size_t start, std::size_t* consumed) {
  static const char* kNames[] = {"VII", "III", "II", "IV", "VI", "I", "V"};
  static const int kDegrees[] = {6, 2, 1, 3, 5, 0, 4};
  for (int i = 0; i < 7; ++i) {
    const std::string name = kNames[i];
    if (upper.compare(start, name.size(), name) == 0) {
      if (consumed) {
        *consumed = name.size();
      }
      return kDegrees[i];
    }
  }
  return std::nullopt;
}

std::optional<RomanSpec> parse_roman_spec(const std::string& token) {
  const std::string raw = trim_copy(token);
  if (raw.empty()) {
    return std::nullopt;
  }
  RomanSpec spec;
  std::size_t i = 0;
  while (i < raw.size()) {
    if (raw[i] == 'b') {
      spec.accidental -= 1;
      ++i;
    } else if (raw[i] == '#') {
      spec.accidental += 1;
      ++i;
    } else {
      break;
    }
  }
  if (i >= raw.size()) {
    return std::nullopt;
  }
  spec.uppercase = std::isupper(static_cast<unsigned char>(raw[i])) != 0;
  std::string upper = raw;
  for (char& ch : upper) {
    ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  }
  std::size_t consumed = 0;
  const auto degree = match_roman(upper, i, &consumed);
  if (!degree) {
    return std::nullopt;
  }
  spec.degree = *degree;
  spec.suffix = raw.substr(i + consumed);
  return spec;
}

Chord make_chord(int root_pc, ChordQuality quality, const std::string& symbol, bool flats) {
  Chord chord;
  chord.root_pc = wrap_pc(root_pc);
  chord.quality = quality;
  chord.root_name = pitch_class_name(chord.root_pc, flats);
  chord.quality_name = quality_name(quality);
  chord.symbol = symbol;
  chord.intervals = quality_intervals(quality);
  return chord;
}

int voicing_cost(const std::vector<int>& a, const std::vector<int>& b) {
  if (a.size() != b.size()) {
    return std::numeric_limits<int>::max() / 4;
  }
  int cost = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    cost += std::abs(a[i] - b[i]);
  }
  return cost;
}

bool pitches_in_window(const std::vector<int>& pitches, int lo, int hi) {
  for (int pitch : pitches) {
    if (pitch < lo || pitch > hi || !midi_in_range(pitch)) {
      return false;
    }
  }
  return !pitches.empty();
}

std::vector<int> invert_pitches(std::vector<int> pitches, int inversion) {
  if (pitches.empty()) {
    return pitches;
  }
  std::sort(pitches.begin(), pitches.end());
  const int steps = inversion % static_cast<int>(pitches.size());
  for (int i = 0; i < steps; ++i) {
    pitches[0] += 12;
    std::sort(pitches.begin(), pitches.end());
  }
  return pitches;
}

std::vector<int> drop2(std::vector<int> pitches) {
  if (pitches.size() < 3) {
    return pitches;
  }
  std::sort(pitches.begin(), pitches.end());
  pitches[pitches.size() - 2] -= 12;
  std::sort(pitches.begin(), pitches.end());
  return pitches;
}

}  // namespace

std::vector<int> quality_intervals(ChordQuality quality) {
  switch (quality) {
    case ChordQuality::Major:
      return {0, 4, 7};
    case ChordQuality::Minor:
      return {0, 3, 7};
    case ChordQuality::Diminished:
      return {0, 3, 6};
    case ChordQuality::Augmented:
      return {0, 4, 8};
    case ChordQuality::Dominant7:
      return {0, 4, 7, 10};
    case ChordQuality::Major7:
      return {0, 4, 7, 11};
    case ChordQuality::Minor7:
      return {0, 3, 7, 10};
    case ChordQuality::Dim7:
      return {0, 3, 6, 9};
    case ChordQuality::HalfDim:
      return {0, 3, 6, 10};
    case ChordQuality::Sus2:
      return {0, 2, 7};
    case ChordQuality::Sus4:
      return {0, 5, 7};
  }
  return {0, 4, 7};
}

const char* quality_name(ChordQuality quality) {
  switch (quality) {
    case ChordQuality::Major:
      return "major";
    case ChordQuality::Minor:
      return "minor";
    case ChordQuality::Diminished:
      return "diminished";
    case ChordQuality::Augmented:
      return "augmented";
    case ChordQuality::Dominant7:
      return "dominant7";
    case ChordQuality::Major7:
      return "major7";
    case ChordQuality::Minor7:
      return "minor7";
    case ChordQuality::Dim7:
      return "diminished7";
    case ChordQuality::HalfDim:
      return "half_diminished";
    case ChordQuality::Sus2:
      return "sus2";
    case ChordQuality::Sus4:
      return "sus4";
  }
  return "major";
}

std::optional<ChordQuality> parse_chord_quality(const std::string& raw, bool default_minor) {
  const std::string s = quality_slug(raw);
  if (s.empty()) {
    return default_minor ? ChordQuality::Minor : ChordQuality::Major;
  }
  if (s == "m" || s == "min" || s == "minor" || s == "mi") {
    return ChordQuality::Minor;
  }
  if (s == "maj" || s == "major" || s == "ma") {
    return ChordQuality::Major;
  }
  if (s == "7" || s == "dom7" || s == "dom") {
    return default_minor ? ChordQuality::Minor7 : ChordQuality::Dominant7;
  }
  if (s == "maj7" || s == "major7" || s == "m7maj" || s == "ma7") {
    return ChordQuality::Major7;
  }
  if (s == "m7" || s == "min7" || s == "minor7" || s == "mi7") {
    return ChordQuality::Minor7;
  }
  if (s == "dim7" || s == "o7") {
    return ChordQuality::Dim7;
  }
  if (s == "dim" || s == "o" || s == "0") {
    return ChordQuality::Diminished;
  }
  if (s == "aug" || s == "+" || s == "augmented") {
    return ChordQuality::Augmented;
  }
  if (s == "m7b5" || s == "min7b5" || s == "hdim" || s == "halfdim" || s == "halfdiminished") {
    return ChordQuality::HalfDim;
  }
  if (s == "sus2") {
    return ChordQuality::Sus2;
  }
  if (s == "sus4" || s == "sus") {
    return ChordQuality::Sus4;
  }
  return std::nullopt;
}

bool looks_like_roman(const std::string& token) {
  const std::string raw = trim_copy(token);
  std::size_t i = 0;
  while (i < raw.size() && (raw[i] == 'b' || raw[i] == '#')) {
    ++i;
  }
  if (i >= raw.size()) {
    return false;
  }
  std::string upper = raw.substr(i);
  for (char& ch : upper) {
    ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  }
  std::size_t consumed = 0;
  return match_roman(upper, 0, &consumed).has_value();
}

std::optional<Chord> parse_roman_numeral(const std::string& token, const Key& key) {
  const auto spec = parse_roman_spec(token);
  if (!spec) {
    return std::nullopt;
  }
  const auto quality = parse_chord_quality(spec->suffix, !spec->uppercase);
  if (!quality) {
    return std::nullopt;
  }
  const int root_pc = degree_pitch_class(key, spec->degree, spec->accidental);
  return make_chord(root_pc, *quality, trim_copy(token), key.prefer_flats);
}

std::optional<Chord> parse_chord_symbol(const std::string& token) {
  const std::string raw = trim_copy(token);
  if (raw.empty()) {
    return std::nullopt;
  }
  std::size_t root_len = 1;
  if (raw.size() >= 2) {
    const char mark = raw[1];
    if (mark == '#' || mark == 'b' || mark == 'x' || mark == 'X' || mark == 's' || mark == 'S') {
      root_len = 2;
      if (raw.size() >= 3 && raw[1] == 'b' && raw[2] == 'b') {
        root_len = 3;
      }
    }
  }
  const auto pc = parse_pitch_class(raw.substr(0, root_len));
  if (!pc) {
    return std::nullopt;
  }
  const std::string rest = raw.substr(root_len);
  const bool default_minor = false;
  const auto quality = parse_chord_quality(rest, default_minor);
  if (!quality) {
    return std::nullopt;
  }
  const bool flats = raw.find('b') != std::string::npos;
  return make_chord(*pc, *quality, raw, flats);
}

std::optional<Chord> parse_chord_token(const std::string& token, const Key& key) {
  if (looks_like_roman(token)) {
    return parse_roman_numeral(token, key);
  }
  return parse_chord_symbol(token);
}

std::vector<int> voice_chord(const Chord& chord, int octave, const std::string& voicing, int inversion) {
  const int root_midi = midi_from_pitch_class(chord.root_pc, octave);
  std::vector<int> pitches;
  pitches.reserve(chord.intervals.size());
  for (int interval : chord.intervals) {
    pitches.push_back(root_midi + interval);
  }
  pitches = invert_pitches(std::move(pitches), inversion < 0 ? 0 : inversion);
  std::string kind = ascii_lower(trim_copy(voicing));
  if (kind.empty()) {
    kind = "close";
  }
  if (kind == "open") {
    pitches = drop2(std::move(pitches));
  }
  return pitches;
}

std::vector<int> apply_voice_leading(const std::vector<int>& previous, const std::vector<int>& next) {
  if (previous.empty() || next.empty() || previous.size() != next.size()) {
    return next;
  }
  std::vector<int> best = next;
  int best_cost = voicing_cost(previous, next);
  const int n = static_cast<int>(next.size());
  for (int inversion = 0; inversion < n; ++inversion) {
    std::vector<int> candidate = invert_pitches(next, inversion);
    for (int shift : {-12, 0, 12}) {
      std::vector<int> shifted = candidate;
      for (int& pitch : shifted) {
        pitch += shift;
      }
      if (!pitches_in_window(shifted, 36, 96)) {
        continue;
      }
      const int cost = voicing_cost(previous, shifted);
      if (cost < best_cost) {
        best_cost = cost;
        best = std::move(shifted);
      }
    }
  }
  return best;
}

}  // namespace rpos
