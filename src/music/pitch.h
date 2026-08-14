#pragma once

#include <optional>
#include <string>

namespace rpos {

inline constexpr int kMidiMin = 0;
inline constexpr int kMidiMax = 127;
inline constexpr int kMiddleC = 60;

std::string trim_copy(const std::string& value);
std::string ascii_lower(const std::string& value);

std::optional<int> parse_pitch_class(const std::string& name);
std::string pitch_class_name(int pc, bool flats = false);
int midi_from_pitch_class(int pc, int octave);
int pitch_class_from_midi(int midi);
bool midi_in_range(int pitch);

}  // namespace rpos
