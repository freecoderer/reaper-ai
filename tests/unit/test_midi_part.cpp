#include "production/midi_part.h"

#include <cmath>
#include <cstdio>
#include <string>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

namespace {

bool close(double actual, double expected, double tol) {
  return std::fabs(actual - expected) <= tol;
}

int min_pitch(const std::vector<rpos::Note>& notes) {
  int lowest = 127;
  for (const rpos::Note& note : notes) {
    if (note.pitch < lowest) {
      lowest = note.pitch;
    }
  }
  return lowest;
}

int max_pitch(const std::vector<rpos::Note>& notes) {
  int highest = 0;
  for (const rpos::Note& note : notes) {
    if (note.pitch > highest) {
      highest = note.pitch;
    }
  }
  return highest;
}

}  // namespace

int main() {
  CHECK(rpos::normalize_midi_part_role("Synth Melody") == "melody");
  CHECK(rpos::normalize_midi_part_role("bassline") == "bass");
  CHECK(rpos::normalize_midi_part_role("arp") == "arpeggio");
  CHECK(rpos::normalize_midi_part_role("counter-melody") == "counter_melody");
  CHECK(rpos::midi_part_role_supported("pad"));
  CHECK(!rpos::midi_part_role_supported("drums"));
  CHECK(rpos::normalize_midi_part_style("Dream Pop") == "dream_pop");
  CHECK(rpos::midi_part_style_supported("dream-pop"));
  CHECK(!rpos::midi_part_style_supported("shoegaze"));
  CHECK(rpos::default_track_name_for_midi_role("melody") == "AI Melody");

  {
    rpos::MidiPartSpec spec;
    spec.role = "keys";
    CHECK(!rpos::validate_midi_part_spec(spec).empty());
  }

  {
    rpos::MidiPartSpec spec;
    spec.role = "melody";
    spec.style = "shoegaze";
    CHECK(!rpos::validate_midi_part_spec(spec).empty());
  }

  const char* roles[] = {"melody", "bass", "chords", "arpeggio", "pad", "counter_melody"};
  for (const char* role : roles) {
    rpos::MidiPartSpec spec;
    spec.role = role;
    spec.style = "dream_pop";
    spec.key = "A";
    spec.mode = "minor";
    spec.bars = 8.0;
    rpos::MidiPartResult result;
    CHECK(rpos::compile_midi_part(spec, &result));
    CHECK(result.error.empty());
    CHECK(result.role == role);
    CHECK(result.style == "dream_pop");
    CHECK(!result.notes.empty());
    CHECK(result.harmony.size() == 4);
    CHECK(close(result.phrase.length_bars, 8.0, 1e-9));
    for (const rpos::Note& note : result.notes) {
      CHECK(note.pitch >= 0 && note.pitch <= 127);
      CHECK(note.velocity >= 1 && note.velocity <= 127);
      CHECK(note.start_qn >= -1e-9);
      CHECK(note.length_qn > 0.0);
    }
  }

  {
    rpos::MidiPartSpec melody;
    melody.role = "melody";
    melody.key = "C";
    melody.mode = "major";
    melody.bars = 8.0;
    rpos::MidiPartResult melody_out;
    CHECK(rpos::compile_midi_part(melody, &melody_out));

    rpos::MidiPartSpec bass;
    bass.role = "bass";
    bass.key = "C";
    bass.mode = "major";
    bass.bars = 8.0;
    rpos::MidiPartResult bass_out;
    CHECK(rpos::compile_midi_part(bass, &bass_out));
    CHECK(max_pitch(bass_out.notes) <= 52);
    CHECK(min_pitch(melody_out.notes) >= 60);
    CHECK(min_pitch(melody_out.notes) > max_pitch(bass_out.notes));
  }

  {
    rpos::MidiPartSpec spec;
    spec.role = "melody";
    spec.bars = 8.0;
    rpos::MidiPartResult result;
    CHECK(rpos::compile_midi_part(spec, &result));
    CHECK(result.harmony[0] == "I");
  }

  {
    rpos::MidiPartSpec a;
    a.role = "melody";
    a.key = "C";
    a.bars = 8.0;
    rpos::MidiPartResult first;
    rpos::MidiPartResult second;
    CHECK(rpos::compile_midi_part(a, &first));
    CHECK(rpos::compile_midi_part(a, &second));
    CHECK(first.notes.size() == second.notes.size());
    CHECK(first.notes.front().pitch == second.notes.front().pitch);
  }

  return 0;
}
