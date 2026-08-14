#pragma once

#include "music/scale.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

enum class ChordQuality {
  Major,
  Minor,
  Diminished,
  Augmented,
  Dominant7,
  Major7,
  Minor7,
  Dim7,
  HalfDim,
  Sus2,
  Sus4,
};

struct Chord {
  int root_pc = 0;
  ChordQuality quality = ChordQuality::Major;
  std::string root_name;
  std::string quality_name;
  std::string symbol;
  std::vector<int> intervals;
};

std::vector<int> quality_intervals(ChordQuality quality);
const char* quality_name(ChordQuality quality);
std::optional<ChordQuality> parse_chord_quality(const std::string& raw, bool default_minor);
bool looks_like_roman(const std::string& token);
std::optional<Chord> parse_roman_numeral(const std::string& token, const Key& key);
std::optional<Chord> parse_chord_symbol(const std::string& token);
std::optional<Chord> parse_chord_token(const std::string& token, const Key& key);
std::vector<int> voice_chord(const Chord& chord, int octave, const std::string& voicing, int inversion);
std::vector<int> apply_voice_leading(const std::vector<int>& previous, const std::vector<int>& next);

}  // namespace rpos
