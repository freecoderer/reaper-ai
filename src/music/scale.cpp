#include "music/scale.h"

#include "music/pitch.h"

namespace rpos {
namespace {

bool uses_flats(const std::string& root_name) {
  return root_name.find('b') != std::string::npos || root_name == "F";
}

}  // namespace

std::optional<Mode> parse_mode(const std::string& raw) {
  std::string value = ascii_lower(trim_copy(raw));
  for (char& ch : value) {
    if (ch == '-' || ch == ' ') {
      ch = '_';
    }
  }
  if (value.empty() || value == "major" || value == "ionian" || value == "maj") {
    return Mode::Major;
  }
  if (value == "minor" || value == "aeolian" || value == "min" || value == "natural_minor") {
    return Mode::Minor;
  }
  if (value == "dorian") {
    return Mode::Dorian;
  }
  if (value == "phrygian") {
    return Mode::Phrygian;
  }
  if (value == "lydian") {
    return Mode::Lydian;
  }
  if (value == "mixolydian") {
    return Mode::Mixolydian;
  }
  if (value == "locrian") {
    return Mode::Locrian;
  }
  if (value == "harmonic_minor" || value == "harmonicminor") {
    return Mode::HarmonicMinor;
  }
  if (value == "melodic_minor" || value == "melodicminor") {
    return Mode::MelodicMinor;
  }
  return std::nullopt;
}

const char* mode_name(Mode mode) {
  switch (mode) {
    case Mode::Major:
      return "major";
    case Mode::Minor:
      return "minor";
    case Mode::Dorian:
      return "dorian";
    case Mode::Phrygian:
      return "phrygian";
    case Mode::Lydian:
      return "lydian";
    case Mode::Mixolydian:
      return "mixolydian";
    case Mode::Locrian:
      return "locrian";
    case Mode::HarmonicMinor:
      return "harmonic_minor";
    case Mode::MelodicMinor:
      return "melodic_minor";
  }
  return "major";
}

std::array<int, 7> scale_intervals(Mode mode) {
  switch (mode) {
    case Mode::Major:
      return {0, 2, 4, 5, 7, 9, 11};
    case Mode::Minor:
      return {0, 2, 3, 5, 7, 8, 10};
    case Mode::Dorian:
      return {0, 2, 3, 5, 7, 9, 10};
    case Mode::Phrygian:
      return {0, 1, 3, 5, 7, 8, 10};
    case Mode::Lydian:
      return {0, 2, 4, 6, 7, 9, 11};
    case Mode::Mixolydian:
      return {0, 2, 4, 5, 7, 9, 10};
    case Mode::Locrian:
      return {0, 1, 3, 5, 6, 8, 10};
    case Mode::HarmonicMinor:
      return {0, 2, 3, 5, 7, 8, 11};
    case Mode::MelodicMinor:
      return {0, 2, 3, 5, 7, 9, 11};
  }
  return {0, 2, 4, 5, 7, 9, 11};
}

std::array<int, 7> scale_pitch_classes(const Key& key) {
  std::array<int, 7> pcs{};
  const auto intervals = scale_intervals(key.mode);
  for (int i = 0; i < 7; ++i) {
    pcs[static_cast<std::size_t>(i)] = (key.root_pc + intervals[static_cast<std::size_t>(i)]) % 12;
  }
  return pcs;
}

int degree_pitch_class(const Key& key, int degree, int accidental) {
  int index = degree % 7;
  if (index < 0) {
    index += 7;
  }
  const auto intervals = scale_intervals(key.mode);
  int pc = key.root_pc + intervals[static_cast<std::size_t>(index)] + accidental;
  pc %= 12;
  if (pc < 0) {
    pc += 12;
  }
  return pc;
}

std::optional<Key> parse_key(const std::string& root, const std::string& mode) {
  const auto pc = parse_pitch_class(root);
  const auto parsed_mode = parse_mode(mode.empty() ? "major" : mode);
  if (!pc || !parsed_mode) {
    return std::nullopt;
  }
  Key key;
  key.root_pc = *pc;
  key.mode = *parsed_mode;
  key.root_name = pitch_class_name(*pc, uses_flats(trim_copy(root)));
  key.prefer_flats = uses_flats(key.root_name);
  return key;
}

}  // namespace rpos
