#include "music/progression.h"

#include "music/chord.h"
#include "music/pitch.h"
#include "music/rhythm.h"
#include "timeline/convert.h"

namespace rpos {
namespace {

bool valid_voicing(const std::string& voicing) {
  const std::string value = ascii_lower(trim_copy(voicing));
  return value.empty() || value == "close" || value == "open";
}

std::string voicing_or_close(const std::string& voicing) {
  const std::string value = ascii_lower(trim_copy(voicing));
  return value.empty() ? "close" : value;
}

bool pitches_ok(const std::vector<int>& pitches) {
  for (int pitch : pitches) {
    if (!midi_in_range(pitch)) {
      return false;
    }
  }
  return !pitches.empty();
}

}  // namespace

std::string validate_progression_spec(const ProgressionSpec& spec) {
  if (!parse_key(spec.key, spec.mode.empty() ? "major" : spec.mode)) {
    if (!parse_pitch_class(spec.key)) {
      return "create_chord_progression.key must be a pitch class such as D, F#, or Bb.";
    }
    return "create_chord_progression.mode must be a known mode such as major or minor.";
  }
  if (spec.symbols.empty() || spec.symbols.size() > 32) {
    return "create_chord_progression.progression must contain 1-32 chord symbols.";
  }
  if (spec.bars < 0.001 || spec.bars > 10000.0) {
    return "create_chord_progression.bars must be between 0.001 and 10000.0.";
  }
  if (spec.octave < 1 || spec.octave > 7) {
    return "create_chord_progression.octave must be an integer 1-7.";
  }
  if (!valid_voicing(spec.voicing)) {
    return "create_chord_progression.voicing must be close or open.";
  }
  if (spec.inversion < 0 || spec.inversion > 3) {
    return "create_chord_progression.inversion must be an integer 0-3.";
  }
  if (spec.velocity < 1 || spec.velocity > 127) {
    return "create_chord_progression.velocity must be an integer 1-127.";
  }
  if (spec.channel < 0 || spec.channel > 15) {
    return "create_chord_progression.channel must be an integer 0-15.";
  }
  const auto key = parse_key(spec.key, spec.mode.empty() ? "major" : spec.mode);
  for (std::size_t i = 0; i < spec.symbols.size(); ++i) {
    if (!parse_chord_token(spec.symbols[i], *key)) {
      return "create_chord_progression.progression[" + std::to_string(i) +
             "] is not a valid roman numeral or chord symbol.";
    }
  }
  return {};
}

bool compile_chord_progression(const ProgressionSpec& spec, ProgressionResult* out) {
  ProgressionResult result;
  const std::string error = validate_progression_spec(spec);
  if (!error.empty()) {
    if (out) {
      result.error = error;
      *out = std::move(result);
    }
    return false;
  }

  const auto key = parse_key(spec.key, spec.mode.empty() ? "major" : spec.mode);
  result.key = *key;

  double total_qn = spec.total_qn;
  if (total_qn <= 0.0) {
    total_qn = bars_to_qn(spec.bars, spec.time_signature);
  }
  const RhythmPattern rhythm = even_grid(static_cast<int>(spec.symbols.size()), total_qn);
  const std::string voicing = voicing_or_close(spec.voicing);
  std::vector<int> previous;

  for (std::size_t i = 0; i < spec.symbols.size(); ++i) {
    const auto chord = parse_chord_token(spec.symbols[i], *key);
    ProgressionChord placed;
    placed.symbol = spec.symbols[i];
    placed.root = chord->root_name;
    placed.quality = chord->quality_name;
    placed.root_pc = chord->root_pc;
    placed.pitches = voice_chord(*chord, spec.octave, voicing, i == 0 ? spec.inversion : 0);
    if (spec.voice_leading && i > 0) {
      placed.pitches = apply_voice_leading(previous, placed.pitches);
    }
    if (!pitches_ok(placed.pitches)) {
      result.error = "create_chord_progression produced a MIDI pitch outside 0-127.";
      if (out) {
        *out = std::move(result);
      }
      return false;
    }
    if (spec.include_bass) {
      placed.bass_pitch = midi_from_pitch_class(chord->root_pc, spec.octave - 1);
      if (!midi_in_range(placed.bass_pitch)) {
        result.error = "create_chord_progression bass pitch is outside 0-127.";
        if (out) {
          *out = std::move(result);
        }
        return false;
      }
    }
    if (i < rhythm.events.size()) {
      placed.start_qn = rhythm.events[i].start_qn;
      placed.length_qn = rhythm.events[i].length_qn;
    }
    previous = placed.pitches;

    auto emit = [&](int pitch, int velocity) {
      Note note;
      note.pitch = pitch;
      note.velocity = velocity;
      note.channel = spec.channel;
      note.start_qn = placed.start_qn;
      note.length_qn = placed.length_qn;
      result.notes.push_back(note);
    };
    const int velocity = spec.velocity;
    for (int pitch : placed.pitches) {
      emit(pitch, velocity);
    }
    if (placed.bass_pitch >= 0) {
      emit(placed.bass_pitch, velocity);
    }
    result.chords.push_back(std::move(placed));
  }

  result.phrase.start = {1, 1, 0};
  result.phrase.length_bars = spec.bars;
  result.phrase.motif = "chord_progression";
  result.phrase.energy = 0.5;

  result.section.type = "custom";
  result.section.start = {1, 1, 0};
  result.section.length_bars = spec.bars;
  result.section.energy = 0.5;
  result.section.harmony = spec.symbols;
  result.section.instrumentation = {"piano"};

  if (out) {
    *out = std::move(result);
  }
  return true;
}

}  // namespace rpos
