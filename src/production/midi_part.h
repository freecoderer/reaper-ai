#pragma once

#include "music/representation.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr const char* kDefaultMidiPartStyle = "dream_pop";
inline constexpr double kDefaultMidiPartBars = 8.0;

struct StylePolicy {
  std::string name;
  double density = 0.42;
  double motif_repetition = 0.85;
  double rhythmic_complexity = 0.35;
  bool chord_extensions = true;
  bool voice_leading = true;
  int velocity_lo = 56;
  int velocity_hi = 88;
  int register_lo = 48;
  int register_hi = 84;
};

struct MidiPartSpec {
  std::string role;
  std::string style = kDefaultMidiPartStyle;
  std::string key;
  std::string mode;
  std::vector<std::string> progression;
  double bars = kDefaultMidiPartBars;
  std::optional<int> octave;
  std::optional<double> density;
  std::string track_name;
};

struct MidiPartResult {
  std::string role;
  std::string style;
  std::string track_name;
  std::vector<Note> notes;
  Phrase phrase;
  MusicalSection section;
  std::vector<std::string> harmony;
  std::string error;
};

std::string normalize_midi_part_role(const std::string& role);
bool midi_part_role_supported(const std::string& role);
std::string default_track_name_for_midi_role(const std::string& role);
std::string normalize_midi_part_style(const std::string& style);
bool midi_part_style_supported(const std::string& style);
StylePolicy style_policy(const std::string& style);
std::string validate_midi_part_spec(const MidiPartSpec& spec);
bool compile_midi_part(const MidiPartSpec& spec, MidiPartResult* out);

}  // namespace rpos
