#pragma once

#include "music/representation.h"
#include "music/scale.h"

#include <string>
#include <vector>

namespace rpos {

struct ProgressionChord {
  std::string symbol;
  std::string root;
  std::string quality;
  int root_pc = 0;
  std::vector<int> pitches;
  int bass_pitch = -1;
  double start_qn = 0.0;
  double length_qn = 0.0;
};

struct ProgressionSpec {
  std::string key;
  std::string mode = "major";
  std::vector<std::string> symbols;
  double bars = 8.0;
  double total_qn = 0.0;
  int octave = 4;
  std::string voicing = "close";
  int inversion = 0;
  bool voice_leading = true;
  bool include_bass = false;
  int velocity = 96;
  int channel = 0;
  TimeSignature time_signature{4, 4};
};

struct ProgressionResult {
  Key key;
  std::vector<ProgressionChord> chords;
  std::vector<Note> notes;
  Phrase phrase;
  MusicalSection section;
  std::string error;
};

std::string validate_progression_spec(const ProgressionSpec& spec);
bool compile_chord_progression(const ProgressionSpec& spec, ProgressionResult* out);

}  // namespace rpos
