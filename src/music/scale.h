#pragma once

#include <array>
#include <optional>
#include <string>

namespace rpos {

enum class Mode {
  Major,
  Minor,
  Dorian,
  Phrygian,
  Lydian,
  Mixolydian,
  Locrian,
  HarmonicMinor,
  MelodicMinor,
};

struct Key {
  int root_pc = 0;
  Mode mode = Mode::Major;
  std::string root_name;
  bool prefer_flats = false;
};

std::optional<Mode> parse_mode(const std::string& raw);
const char* mode_name(Mode mode);
std::array<int, 7> scale_intervals(Mode mode);
std::array<int, 7> scale_pitch_classes(const Key& key);
int degree_pitch_class(const Key& key, int degree, int accidental = 0);
std::optional<Key> parse_key(const std::string& root, const std::string& mode);

}  // namespace rpos
