#include "music/chord.h"
#include "music/pitch.h"
#include "music/progression.h"
#include "music/rhythm.h"
#include "music/scale.h"
#include "timeline/convert.h"

#include <cstdio>
#include <set>
#include <string>
#include <vector>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

namespace {

std::set<int> pitch_classes(const std::vector<int>& pitches) {
  std::set<int> pcs;
  for (int pitch : pitches) {
    pcs.insert(rpos::pitch_class_from_midi(pitch));
  }
  return pcs;
}

}  // namespace

int main() {
  CHECK(rpos::parse_pitch_class("C").value_or(-1) == 0);
  CHECK(rpos::parse_pitch_class("D").value_or(-1) == 2);
  CHECK(rpos::parse_pitch_class("F#").value_or(-1) == 6);
  CHECK(rpos::parse_pitch_class("Bb").value_or(-1) == 10);
  CHECK(rpos::midi_from_pitch_class(0, 4) == 60);
  CHECK(rpos::midi_from_pitch_class(2, 4) == 62);
  CHECK(rpos::pitch_class_name(2, false) == "D");
  CHECK(rpos::pitch_class_name(10, true) == "Bb");

  const auto d_major = rpos::parse_key("D", "major");
  CHECK(d_major.has_value());
  CHECK(d_major->root_pc == 2);
  CHECK(d_major->mode == rpos::Mode::Major);
  const auto pcs = rpos::scale_pitch_classes(*d_major);
  CHECK(pcs[0] == 2);
  CHECK(pcs[1] == 4);
  CHECK(pcs[2] == 6);
  CHECK(pcs[3] == 7);
  CHECK(pcs[4] == 9);
  CHECK(pcs[5] == 11);
  CHECK(pcs[6] == 1);

  CHECK(rpos::degree_pitch_class(*d_major, 0) == 2);
  CHECK(rpos::degree_pitch_class(*d_major, 4) == 9);
  CHECK(rpos::degree_pitch_class(*d_major, 5) == 11);
  CHECK(rpos::degree_pitch_class(*d_major, 3) == 7);

  CHECK(rpos::looks_like_roman("I"));
  CHECK(rpos::looks_like_roman("vi"));
  CHECK(rpos::looks_like_roman("bVII"));
  CHECK(!rpos::looks_like_roman("Bb"));
  CHECK(!rpos::looks_like_roman("D"));

  const auto tonic = rpos::parse_roman_numeral("I", *d_major);
  CHECK(tonic.has_value());
  CHECK(tonic->root_pc == 2);
  CHECK(tonic->quality == rpos::ChordQuality::Major);
  CHECK(tonic->intervals.size() == 3);

  const auto dominant = rpos::parse_roman_numeral("V", *d_major);
  CHECK(dominant.has_value());
  CHECK(dominant->root_pc == 9);
  CHECK(dominant->quality == rpos::ChordQuality::Major);

  const auto submediant = rpos::parse_roman_numeral("vi", *d_major);
  CHECK(submediant.has_value());
  CHECK(submediant->root_pc == 11);
  CHECK(submediant->quality == rpos::ChordQuality::Minor);

  const auto subdominant = rpos::parse_roman_numeral("IV", *d_major);
  CHECK(subdominant.has_value());
  CHECK(subdominant->root_pc == 7);
  CHECK(subdominant->quality == rpos::ChordQuality::Major);

  const auto b_minor = rpos::parse_chord_symbol("Bm");
  CHECK(b_minor.has_value());
  CHECK(b_minor->root_pc == 11);
  CHECK(b_minor->quality == rpos::ChordQuality::Minor);

  const std::vector<int> d_close = rpos::voice_chord(*tonic, 4, "close", 0);
  CHECK(d_close.size() == 3);
  CHECK(d_close[0] == 62);
  CHECK(d_close[1] == 66);
  CHECK(d_close[2] == 69);

  const auto rhythm = rpos::even_grid(4, 32.0);
  CHECK(rhythm.events.size() == 4);
  CHECK(rhythm.events[0].start_qn == 0.0);
  CHECK(rhythm.events[0].length_qn == 8.0);
  CHECK(rhythm.events[3].start_qn == 24.0);

  rpos::ProgressionSpec spec;
  spec.key = "D";
  spec.mode = "major";
  spec.symbols = {"I", "V", "vi", "IV"};
  spec.bars = 8.0;
  spec.octave = 4;
  spec.voicing = "close";
  spec.voice_leading = false;
  spec.include_bass = false;
  spec.velocity = 96;

  rpos::ProgressionResult generated;
  CHECK(rpos::compile_chord_progression(spec, &generated));
  CHECK(generated.error.empty());
  CHECK(generated.chords.size() == 4);
  CHECK(generated.notes.size() == 12);
  CHECK(generated.phrase.length_bars == 8.0);
  CHECK(generated.section.harmony.size() == 4);

  CHECK(generated.chords[0].root_pc == 2);
  CHECK(generated.chords[1].root_pc == 9);
  CHECK(generated.chords[2].root_pc == 11);
  CHECK(generated.chords[3].root_pc == 7);
  CHECK(generated.chords[0].pitches[0] == 62);
  CHECK(generated.chords[0].pitches[1] == 66);
  CHECK(generated.chords[0].pitches[2] == 69);
  CHECK(generated.chords[0].start_qn == 0.0);
  CHECK(generated.chords[0].length_qn == 8.0);
  CHECK(generated.chords[1].start_qn == 8.0);
  CHECK(generated.chords[3].start_qn == 24.0);

  CHECK(pitch_classes(generated.chords[0].pitches) == std::set<int>({2, 6, 9}));
  CHECK(pitch_classes(generated.chords[1].pitches) == std::set<int>({9, 1, 4}));
  CHECK(pitch_classes(generated.chords[2].pitches) == std::set<int>({11, 2, 6}));
  CHECK(pitch_classes(generated.chords[3].pitches) == std::set<int>({7, 11, 2}));

  spec.voice_leading = true;
  rpos::ProgressionResult led;
  CHECK(rpos::compile_chord_progression(spec, &led));
  CHECK(led.chords.size() == 4);
  CHECK(pitch_classes(led.chords[0].pitches) == std::set<int>({2, 6, 9}));
  CHECK(pitch_classes(led.chords[1].pitches) == std::set<int>({9, 1, 4}));
  CHECK(pitch_classes(led.chords[2].pitches) == std::set<int>({11, 2, 6}));
  CHECK(pitch_classes(led.chords[3].pitches) == std::set<int>({7, 11, 2}));

  spec.include_bass = true;
  rpos::ProgressionResult with_bass;
  CHECK(rpos::compile_chord_progression(spec, &with_bass));
  CHECK(with_bass.notes.size() == 16);
  CHECK(with_bass.chords[0].bass_pitch == 50);

  spec.include_bass = false;
  spec.symbols = {"I", "nope"};
  rpos::ProgressionResult bad;
  CHECK(!rpos::compile_chord_progression(spec, &bad));
  CHECK(!bad.error.empty());

  const auto a_minor = rpos::parse_key("A", "minor");
  CHECK(a_minor.has_value());
  const auto i_minor = rpos::parse_roman_numeral("i", *a_minor);
  CHECK(i_minor.has_value());
  CHECK(i_minor->root_pc == 9);
  CHECK(i_minor->quality == rpos::ChordQuality::Minor);

  std::printf("music_tests: ok\n");
  return 0;
}
