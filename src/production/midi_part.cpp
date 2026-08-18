#include "production/midi_part.h"

#include "music/chord.h"
#include "music/pitch.h"
#include "music/progression.h"
#include "music/scale.h"
#include "timeline/convert.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace rpos {
namespace {

constexpr double kQnEps = 1e-6;
constexpr std::size_t kMaxGeneratedNotes = 512;

std::string collapse_ident(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (char ch : ascii_lower(trim_copy(raw))) {
    if (ch == '-' || ch == ' ' || ch == '_') {
      if (!out.empty() && out.back() != '_') {
        out.push_back('_');
      }
      continue;
    }
    out.push_back(ch);
  }
  while (!out.empty() && out.back() == '_') {
    out.pop_back();
  }
  return out;
}

int clamp_midi(int pitch) {
  return std::clamp(pitch, kMidiMin, kMidiMax);
}

int snap_register(int pitch, int lo, int hi) {
  if (lo > hi) {
    std::swap(lo, hi);
  }
  lo = std::clamp(lo, kMidiMin, kMidiMax);
  hi = std::clamp(hi, kMidiMin, kMidiMax);
  while (pitch < lo) {
    pitch += 12;
  }
  while (pitch > hi) {
    pitch -= 12;
  }
  return clamp_midi(pitch);
}

int velocity_at(const StylePolicy& style, double strength) {
  strength = std::clamp(strength, 0.0, 1.0);
  const int lo = style.velocity_lo;
  const int hi = style.velocity_hi;
  return lo + static_cast<int>(std::llround(strength * static_cast<double>(hi - lo)));
}

double grid_step_qn(const StylePolicy& style) {
  if (style.rhythmic_complexity >= 0.75) {
    return 0.25;
  }
  if (style.rhythmic_complexity >= 0.5) {
    return 0.5;
  }
  if (style.rhythmic_complexity >= 0.25) {
    return 0.5;
  }
  return 1.0;
}

void apply_role_register(StylePolicy* style, const std::string& role) {
  if (!style) {
    return;
  }
  if (role == "bass") {
    style->register_lo = 36;
    style->register_hi = 52;
    style->velocity_lo = 64;
    style->velocity_hi = 96;
  } else if (role == "melody") {
    style->register_lo = 67;
    style->register_hi = 84;
  } else if (role == "counter_melody") {
    style->register_lo = 60;
    style->register_hi = 79;
    style->velocity_lo = std::max(48, style->velocity_lo - 8);
  } else if (role == "pad") {
    style->register_lo = 52;
    style->register_hi = 76;
    style->velocity_lo = 48;
    style->velocity_hi = 72;
  } else if (role == "arpeggio") {
    style->register_lo = 60;
    style->register_hi = 81;
  } else {
    style->register_lo = 48;
    style->register_hi = 72;
  }
}

int default_octave_for_role(const std::string& role) {
  if (role == "bass") {
    return 2;
  }
  if (role == "melody") {
    return 5;
  }
  if (role == "counter_melody") {
    return 4;
  }
  return 4;
}

std::vector<std::string> default_progression(const std::string& mode) {
  const auto parsed = parse_mode(mode.empty() ? "major" : mode);
  if (parsed && (*parsed == Mode::Minor || *parsed == Mode::HarmonicMinor || *parsed == Mode::MelodicMinor)) {
    return {"i", "VI", "III", "VII"};
  }
  return {"I", "V", "vi", "IV"};
}

void push_note(std::vector<Note>* notes, int pitch, int velocity, double start_qn, double length_qn, double total_qn) {
  if (!notes || notes->size() >= kMaxGeneratedNotes || total_qn <= kQnEps) {
    return;
  }
  if (start_qn < -kQnEps || start_qn >= total_qn - kQnEps) {
    return;
  }
  if (length_qn < 0.08) {
    length_qn = 0.08;
  }
  if (start_qn + length_qn > total_qn) {
    length_qn = total_qn - start_qn;
  }
  if (length_qn <= kQnEps) {
    return;
  }
  Note note;
  note.pitch = clamp_midi(pitch);
  note.velocity = std::clamp(velocity, 1, 127);
  note.channel = 0;
  note.start_qn = start_qn;
  note.length_qn = length_qn;
  notes->push_back(note);
}

std::vector<int> chord_pcs(const ProgressionChord& chord) {
  std::vector<int> pcs;
  for (int pitch : chord.pitches) {
    const int pc = pitch_class_from_midi(pitch);
    if (std::find(pcs.begin(), pcs.end(), pc) == pcs.end()) {
      pcs.push_back(pc);
    }
  }
  if (pcs.empty()) {
    pcs.push_back(chord.root_pc);
  }
  return pcs;
}

int passing_pc(const std::array<int, 7>& scale, const std::vector<int>& chord, std::size_t index) {
  for (std::size_t i = 0; i < scale.size(); ++i) {
    const int pc = scale[(index + i) % scale.size()];
    if (std::find(chord.begin(), chord.end(), pc) == chord.end()) {
      return pc;
    }
  }
  return scale[index % scale.size()];
}

int pitch_from_pc(int pc, const StylePolicy& style, int hint) {
  int pitch = midi_from_pitch_class(pc, 4);
  if (hint >= 0) {
    while (pitch - hint > 6) {
      pitch -= 12;
    }
    while (hint - pitch > 6) {
      pitch += 12;
    }
  }
  return snap_register(pitch, style.register_lo, style.register_hi);
}

int ninth_pitch(const ProgressionChord& chord, const StylePolicy& style) {
  return pitch_from_pc((chord.root_pc + 2) % 12, style, chord.pitches.empty() ? -1 : chord.pitches.back());
}

double harmony_total_qn(const ProgressionResult& harmony) {
  if (harmony.chords.empty()) {
    return 0.0;
  }
  const ProgressionChord& last = harmony.chords.back();
  return last.start_qn + last.length_qn;
}

void generate_chords(const ProgressionResult& harmony, const StylePolicy& style, MidiPartResult* out) {
  const double total_qn = harmony_total_qn(harmony);
  int previous = -1;
  for (const ProgressionChord& chord : harmony.chords) {
    std::vector<int> pitches = chord.pitches;
    for (int pitch : pitches) {
      pitch = snap_register(pitch, style.register_lo, style.register_hi);
      if (style.voice_leading && previous >= 0) {
        pitch = snap_register(pitch, style.register_lo, style.register_hi);
      }
      push_note(&out->notes, pitch, velocity_at(style, 0.55), chord.start_qn, chord.length_qn * 0.95, total_qn);
      previous = pitch;
    }
    if (style.chord_extensions) {
      push_note(&out->notes, ninth_pitch(chord, style), velocity_at(style, 0.35), chord.start_qn,
                chord.length_qn * 0.7, total_qn);
    }
  }
}

void generate_pad(const ProgressionResult& harmony, const StylePolicy& style, MidiPartResult* out) {
  const double total_qn = harmony_total_qn(harmony);
  int previous = -1;
  for (const ProgressionChord& chord : harmony.chords) {
    std::vector<int> pitches = chord.pitches;
    if (pitches.size() > 3) {
      pitches.erase(pitches.begin() + 1);
    }
    for (int pitch : pitches) {
      pitch = snap_register(pitch, style.register_lo, style.register_hi);
      if (style.voice_leading && previous >= 0) {
        pitch = snap_register(pitch, std::max(style.register_lo, previous - 7),
                              std::min(style.register_hi, previous + 7));
      }
      push_note(&out->notes, pitch, velocity_at(style, 0.4), chord.start_qn, chord.length_qn * 0.98, total_qn);
      previous = pitch;
    }
    if (style.chord_extensions) {
      push_note(&out->notes, ninth_pitch(chord, style), velocity_at(style, 0.28), chord.start_qn,
                chord.length_qn * 0.98, total_qn);
    }
  }
}

void generate_bass(const ProgressionResult& harmony, const StylePolicy& style, MidiPartResult* out) {
  const double total_qn = harmony_total_qn(harmony);
  for (const ProgressionChord& chord : harmony.chords) {
    const int root = snap_register(midi_from_pitch_class(chord.root_pc, 2), style.register_lo, style.register_hi);
    const int fifth = snap_register(midi_from_pitch_class((chord.root_pc + 7) % 12, 2), style.register_lo,
                                    style.register_hi);
    push_note(&out->notes, root, velocity_at(style, 0.8), chord.start_qn, std::min(1.5, chord.length_qn * 0.45),
              total_qn);
    if (style.density >= 0.3 && chord.length_qn >= 3.0) {
      const int color = (style.density >= 0.7) ? fifth : snap_register(root + 12, style.register_lo, style.register_hi);
      push_note(&out->notes, color, velocity_at(style, 0.55), chord.start_qn + 2.0, 1.0, total_qn);
    }
    if (style.density >= 0.7 && chord.length_qn >= 3.5) {
      push_note(&out->notes, fifth, velocity_at(style, 0.4), chord.start_qn + 3.0, 0.5, total_qn);
    }
  }
}

void generate_arpeggio(const ProgressionResult& harmony, const StylePolicy& style, MidiPartResult* out) {
  const double step = grid_step_qn(style);
  const double total_qn = harmony_total_qn(harmony);
  for (const ProgressionChord& chord : harmony.chords) {
    std::vector<int> tones;
    for (int pitch : chord.pitches) {
      tones.push_back(snap_register(pitch, style.register_lo, style.register_hi));
    }
    if (style.chord_extensions) {
      tones.push_back(ninth_pitch(chord, style));
    }
    if (tones.empty()) {
      continue;
    }
    const int cycle = static_cast<int>(tones.size() * 2 - 2);
    const int span = cycle <= 0 ? 1 : cycle;
    int slot = 0;
    for (double t = chord.start_qn; t < chord.start_qn + chord.length_qn - kQnEps; t += step) {
      int index = slot % span;
      if (index >= static_cast<int>(tones.size())) {
        index = span - index;
      }
      index = std::clamp(index, 0, static_cast<int>(tones.size()) - 1);
      const bool skip = style.density < 0.35 && (slot % 2 == 1);
      if (!skip) {
        push_note(&out->notes, tones[static_cast<std::size_t>(index)], velocity_at(style, 0.45), t, step * 0.9,
                  total_qn);
      }
      ++slot;
    }
  }
}

void generate_line(const ProgressionResult& harmony, const StylePolicy& style, const Key& key, bool counter,
                   MidiPartResult* out) {
  const auto scale = scale_pitch_classes(key);
  const double total_qn = harmony_total_qn(harmony);
  const double delay = counter ? 0.5 : 0.0;
  int previous = -1;
  std::size_t chord_index = 0;
  for (const ProgressionChord& chord : harmony.chords) {
    const std::vector<int> pcs = chord_pcs(chord);
    const int pass = passing_pc(scale, pcs, chord_index);
    std::vector<int> cell = {
        pitch_from_pc(pcs[0], style, previous),
        pitch_from_pc(pcs[std::min<std::size_t>(1, pcs.size() - 1)], style, previous),
        pitch_from_pc(pcs[std::min<std::size_t>(2, pcs.size() - 1)], style, previous),
        pitch_from_pc(pass, style, previous),
    };
    if (style.motif_repetition < 0.5) {
      std::rotate(cell.begin(), cell.begin() + static_cast<std::ptrdiff_t>(chord_index % cell.size()), cell.end());
    }
    const int pattern[4] = {0, 1, 2, 1};
    const double starts[4] = {0.0, 1.0, 2.0, 2.5};
    const double lengths[4] = {0.9, 0.4, 0.4, 0.4};
    const int keep = style.density >= 0.7 ? 4 : (style.density >= 0.35 ? 3 : 2);
    for (int i = 0; i < keep; ++i) {
      if (counter && i == 0) {
        continue;
      }
      const double start = chord.start_qn + delay + starts[i];
      if (start >= chord.start_qn + chord.length_qn - kQnEps) {
        break;
      }
      const int pitch = cell[static_cast<std::size_t>(pattern[i])];
      push_note(&out->notes, pitch, velocity_at(style, counter ? 0.4 : 0.62), start, lengths[i], total_qn);
      previous = pitch;
    }
    ++chord_index;
  }
}

}  // namespace

std::string normalize_midi_part_role(const std::string& role) {
  const std::string value = collapse_ident(role);
  if (value == "lead" || value == "synth" || value == "synth_melody") {
    return "melody";
  }
  if (value == "bassline" || value == "bass_line") {
    return "bass";
  }
  if (value == "chord" || value == "harmony") {
    return "chords";
  }
  if (value == "arp") {
    return "arpeggio";
  }
  if (value == "countermelody" || value == "counter") {
    return "counter_melody";
  }
  return value;
}

bool midi_part_role_supported(const std::string& role) {
  const std::string value = normalize_midi_part_role(role);
  return value == "melody" || value == "bass" || value == "chords" || value == "arpeggio" || value == "pad" ||
         value == "counter_melody";
}

std::string default_track_name_for_midi_role(const std::string& role) {
  const std::string value = normalize_midi_part_role(role);
  if (value == "melody") {
    return "AI Melody";
  }
  if (value == "bass") {
    return "AI Bass";
  }
  if (value == "chords") {
    return "AI Chords";
  }
  if (value == "arpeggio") {
    return "AI Arpeggio";
  }
  if (value == "pad") {
    return "AI Pad";
  }
  if (value == "counter_melody") {
    return "AI Counter Melody";
  }
  return "AI MIDI";
}

std::string normalize_midi_part_style(const std::string& style) {
  const std::string value = collapse_ident(style);
  if (value.empty() || value == "default") {
    return kDefaultMidiPartStyle;
  }
  if (value == "dreampop") {
    return "dream_pop";
  }
  return value;
}

bool midi_part_style_supported(const std::string& style) {
  return normalize_midi_part_style(style) == "dream_pop";
}

StylePolicy style_policy(const std::string& style) {
  StylePolicy policy;
  policy.name = normalize_midi_part_style(style);
  policy.density = 0.42;
  policy.motif_repetition = 0.85;
  policy.rhythmic_complexity = 0.35;
  policy.chord_extensions = true;
  policy.voice_leading = true;
  policy.velocity_lo = 56;
  policy.velocity_hi = 88;
  policy.register_lo = 48;
  policy.register_hi = 84;
  return policy;
}

std::string validate_midi_part_spec(const MidiPartSpec& spec) {
  if (!midi_part_role_supported(spec.role)) {
    return "create_midi_part.role must be melody, bass, chords, arpeggio, pad, or counter_melody.";
  }
  if (!midi_part_style_supported(spec.style.empty() ? kDefaultMidiPartStyle : spec.style)) {
    return "create_midi_part.style is not implemented. Supported: dream_pop.";
  }
  if (spec.bars < 0.001 || spec.bars > 10000.0) {
    return "create_midi_part.bars must be between 0.001 and 10000.0.";
  }
  if (spec.density.has_value() && (*spec.density < 0.0 || *spec.density > 1.0)) {
    return "create_midi_part.density must be between 0.0 and 1.0.";
  }
  if (spec.octave.has_value() && (*spec.octave < 1 || *spec.octave > 7)) {
    return "create_midi_part.octave must be an integer 1-7.";
  }
  if (!spec.track_name.empty() && (spec.track_name.size() > 256 || spec.track_name.find('\0') != std::string::npos)) {
    return "create_midi_part.trackName must be 1-256 characters without NUL.";
  }
  const std::string key = spec.key.empty() ? "C" : spec.key;
  const std::string mode = spec.mode.empty() ? "major" : spec.mode;
  if (!parse_key(key, mode)) {
    if (!parse_pitch_class(key)) {
      return "create_midi_part.key must be a pitch class such as C, F#, or Bb.";
    }
    return "create_midi_part.mode must be a known mode such as major or minor.";
  }
  const std::vector<std::string> symbols = spec.progression.empty() ? default_progression(mode) : spec.progression;
  if (symbols.size() > 32) {
    return "create_midi_part.progression must contain 1-32 chord symbols.";
  }
  ProgressionSpec harmony;
  harmony.key = key;
  harmony.mode = mode;
  harmony.symbols = symbols;
  harmony.bars = spec.bars;
  harmony.octave = spec.octave.value_or(default_octave_for_role(normalize_midi_part_role(spec.role)));
  const std::string error = validate_progression_spec(harmony);
  if (!error.empty()) {
    return error;
  }
  return {};
}

bool compile_midi_part(const MidiPartSpec& spec, MidiPartResult* out) {
  MidiPartResult result;
  result.role = normalize_midi_part_role(spec.role);
  result.style = normalize_midi_part_style(spec.style.empty() ? kDefaultMidiPartStyle : spec.style);
  result.track_name = spec.track_name.empty() ? default_track_name_for_midi_role(result.role) : spec.track_name;

  const std::string error = validate_midi_part_spec(spec);
  if (!error.empty()) {
    result.error = error;
    if (out) {
      *out = std::move(result);
    }
    return false;
  }

  const std::string key_name = spec.key.empty() ? "C" : spec.key;
  const std::string mode = spec.mode.empty() ? "major" : spec.mode;
  const auto key = parse_key(key_name, mode);

  ProgressionSpec harmony_spec;
  harmony_spec.key = key_name;
  harmony_spec.mode = mode;
  harmony_spec.symbols = spec.progression.empty() ? default_progression(mode) : spec.progression;
  harmony_spec.bars = spec.bars;
  harmony_spec.octave = spec.octave.value_or(default_octave_for_role(result.role));
  harmony_spec.voice_leading = true;
  harmony_spec.include_bass = false;
  harmony_spec.velocity = 80;
  harmony_spec.channel = 0;

  ProgressionResult harmony;
  if (!compile_chord_progression(harmony_spec, &harmony)) {
    result.error = harmony.error.empty() ? "Could not compile harmonic context." : harmony.error;
    if (out) {
      *out = std::move(result);
    }
    return false;
  }

  StylePolicy style = style_policy(result.style);
  apply_role_register(&style, result.role);
  if (spec.density.has_value()) {
    style.density = *spec.density;
  }

  if (result.role == "chords") {
    generate_chords(harmony, style, &result);
  } else if (result.role == "pad") {
    generate_pad(harmony, style, &result);
  } else if (result.role == "bass") {
    generate_bass(harmony, style, &result);
  } else if (result.role == "arpeggio") {
    generate_arpeggio(harmony, style, &result);
  } else if (result.role == "counter_melody") {
    generate_line(harmony, style, *key, true, &result);
  } else {
    generate_line(harmony, style, *key, false, &result);
  }

  if (result.notes.empty()) {
    result.error = "create_midi_part produced no MIDI notes.";
    if (out) {
      *out = std::move(result);
    }
    return false;
  }

  result.harmony = harmony_spec.symbols;
  result.phrase = harmony.phrase;
  result.phrase.motif = result.style + "_" + result.role;
  result.section = harmony.section;
  result.section.instrumentation = {result.role};

  if (out) {
    *out = std::move(result);
  }
  return true;
}

}  // namespace rpos
