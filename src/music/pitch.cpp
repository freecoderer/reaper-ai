#include "music/pitch.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace rpos {
namespace {

const char* kSharpNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* kFlatNames[] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
const int kLetterPc[] = {9, 11, 0, 2, 4, 5, 7};  // A B C D E F G

int wrap_pc(int pc) {
  int value = pc % 12;
  if (value < 0) {
    value += 12;
  }
  return value;
}

}  // namespace

std::string trim_copy(const std::string& value) {
  std::size_t begin = 0;
  while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) {
    ++begin;
  }
  std::size_t end = value.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::string ascii_lower(const std::string& value) {
  std::string out = value;
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return out;
}

std::optional<int> parse_pitch_class(const std::string& name) {
  const std::string raw = trim_copy(name);
  if (raw.empty()) {
    return std::nullopt;
  }
  const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(raw[0])));
  if (letter < 'A' || letter > 'G') {
    return std::nullopt;
  }
  int pc = kLetterPc[letter - 'A'];
  std::size_t i = 1;
  while (i < raw.size()) {
    const char mark = raw[i];
    if (mark == '#' || mark == 's' || mark == 'S') {
      pc += 1;
    } else if (mark == 'b') {
      pc -= 1;
    } else if (mark == 'x' || mark == 'X') {
      pc += 2;
    } else {
      return std::nullopt;
    }
    ++i;
  }
  return wrap_pc(pc);
}

std::string pitch_class_name(int pc, bool flats) {
  const int wrapped = wrap_pc(pc);
  return (flats ? kFlatNames : kSharpNames)[wrapped];
}

int midi_from_pitch_class(int pc, int octave) {
  return (octave + 1) * 12 + wrap_pc(pc);
}

int pitch_class_from_midi(int midi) {
  return wrap_pc(midi);
}

bool midi_in_range(int pitch) {
  return pitch >= kMidiMin && pitch <= kMidiMax;
}

}  // namespace rpos
