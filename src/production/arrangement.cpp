#include "production/arrangement.h"

#include "music/pitch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace rpos {
namespace {

constexpr double kAttackEps = 0.05;

std::string slug(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (unsigned char ch : raw) {
    if (std::isalnum(ch)) {
      out.push_back(static_cast<char>(std::tolower(ch)));
    } else if (ch == '-' || ch == '_' || ch == ' ') {
      if (!out.empty() && out.back() != '_') {
        out.push_back('_');
      }
    }
  }
  while (!out.empty() && out.back() == '_') {
    out.pop_back();
  }
  return out;
}

int clamp_velocity(int velocity) {
  if (velocity < 1) {
    return 1;
  }
  if (velocity > 127) {
    return 127;
  }
  return velocity;
}

int velocity_delta(double amount) {
  return static_cast<int>(std::lround(amount * 40.0));
}

bool same_attack(double a, double b) {
  return std::fabs(a - b) <= kAttackEps;
}

bool on_beat(double start_qn) {
  const double beat = std::fmod(start_qn, 1.0);
  const double wrapped = beat < 0.0 ? beat + 1.0 : beat;
  return wrapped <= kAttackEps || wrapped >= 1.0 - kAttackEps;
}

bool is_drum(const ArrangementNote& note) {
  return note.channel == 9;
}

bool has_note(const std::vector<ArrangementNote>& notes, int pitch, int channel, double start_qn) {
  for (const ArrangementNote& note : notes) {
    if (note.pitch == pitch && note.channel == channel && same_attack(note.start_qn, start_qn)) {
      return true;
    }
  }
  return false;
}

bool in_section(const ArrangementNote& note, double length_qn) {
  return note.start_qn >= -kAttackEps && note.start_qn < length_qn - 1e-9;
}

void sort_unique_indices(std::vector<std::size_t>* indices) {
  std::sort(indices->begin(), indices->end());
  indices->erase(std::unique(indices->begin(), indices->end()), indices->end());
}

void compile_increase(const std::vector<ArrangementNote>& notes, const ArrangementSpec& spec,
                      ArrangementDelta* out) {
  const int boost = velocity_delta(spec.amount);
  bool any_drums = false;
  for (std::size_t i = 0; i < notes.size(); ++i) {
    const ArrangementNote& note = notes[i];
    if (!in_section(note, spec.section_length_qn)) {
      continue;
    }
    out->velocity_updates.push_back({i, clamp_velocity(note.velocity + boost)});
    if (is_drum(note)) {
      any_drums = true;
      continue;
    }
    const int octave = note.pitch + 12;
    if (octave <= kMidiMax && !has_note(notes, octave, note.channel, note.start_qn) &&
        !has_note(out->insert, octave, note.channel, note.start_qn)) {
      ArrangementNote extra = note;
      extra.pitch = octave;
      extra.velocity = clamp_velocity(note.velocity - 16);
      extra.source_index = static_cast<int>(i);
      out->insert.push_back(extra);
    }
  }

  if (!any_drums) {
    return;
  }
  int drum_source = -1;
  for (std::size_t i = 0; i < notes.size(); ++i) {
    if (is_drum(notes[i]) && in_section(notes[i], spec.section_length_qn)) {
      drum_source = static_cast<int>(i);
      break;
    }
  }
  const double step = 0.5;
  for (double t = 0.0; t < spec.section_length_qn - 1e-9; t += step) {
    if (has_note(notes, kArrangementHat, 9, t) || has_note(out->insert, kArrangementHat, 9, t)) {
      continue;
    }
    ArrangementNote hat;
    hat.pitch = kArrangementHat;
    hat.velocity = clamp_velocity(48 + static_cast<int>(std::lround(spec.amount * 40.0)));
    hat.channel = 9;
    hat.start_qn = t;
    hat.length_qn = 0.2;
    hat.source_index = drum_source;
    out->insert.push_back(hat);
  }
}

void compile_decrease(const std::vector<ArrangementNote>& notes, const ArrangementSpec& spec,
                      ArrangementDelta* out) {
  const int cut = velocity_delta(spec.amount);
  int kept = 0;
  for (std::size_t i = 0; i < notes.size(); ++i) {
    const ArrangementNote& note = notes[i];
    if (!in_section(note, spec.section_length_qn)) {
      continue;
    }
    ++kept;
    out->velocity_updates.push_back({i, clamp_velocity(note.velocity - cut)});
    if (spec.amount >= 0.5 && !on_beat(note.start_qn)) {
      out->delete_indices.push_back(i);
    }
  }
  if (static_cast<int>(out->delete_indices.size()) >= kept && kept > 0) {
    out->delete_indices.clear();
  }
  sort_unique_indices(&out->delete_indices);
}

void compile_duplicate(const std::vector<ArrangementNote>& notes, const ArrangementSpec& spec,
                       ArrangementDelta* out) {
  int copied = 0;
  for (std::size_t i = 0; i < notes.size(); ++i) {
    const ArrangementNote& note = notes[i];
    if (!in_section(note, spec.section_length_qn)) {
      continue;
    }
    ArrangementNote copy = note;
    const int wobble = (copied % 2 == 0) ? 6 : -6;
    copy.velocity = clamp_velocity(note.velocity + wobble);
    copy.source_index = static_cast<int>(i);
    out->duplicate.push_back(copy);
    ++copied;
  }
}

void compile_layer(const std::vector<ArrangementNote>& notes, const ArrangementSpec& spec,
                   ArrangementDelta* out) {
  const std::string role = spec.layer_role.empty() ? "double" : spec.layer_role;
  if (role == "pad") {
    std::vector<double> attacks;
    for (const ArrangementNote& note : notes) {
      if (!in_section(note, spec.section_length_qn) || is_drum(note)) {
        continue;
      }
      bool seen = false;
      for (double attack : attacks) {
        if (same_attack(attack, note.start_qn)) {
          seen = true;
          break;
        }
      }
      if (!seen) {
        attacks.push_back(note.start_qn);
      }
    }
    std::sort(attacks.begin(), attacks.end());
    for (std::size_t i = 0; i < attacks.size(); ++i) {
      const double start = attacks[i];
      const double next = i + 1 < attacks.size() ? attacks[i + 1] : spec.section_length_qn;
      const double length = std::max(0.25, std::min(next - start, spec.section_length_qn - start));
      bool pcs[12] = {};
      for (const ArrangementNote& note : notes) {
        if (is_drum(note) || !same_attack(note.start_qn, start)) {
          continue;
        }
        pcs[pitch_class_from_midi(note.pitch)] = true;
      }
      for (int pc = 0; pc < 12; ++pc) {
        if (!pcs[pc]) {
          continue;
        }
        ArrangementNote pad;
        pad.pitch = midi_from_pitch_class(pc, 4);
        pad.velocity = clamp_velocity(70);
        pad.channel = 0;
        pad.start_qn = start;
        pad.length_qn = length;
        out->layer.push_back(pad);
      }
    }
    return;
  }

  for (std::size_t i = 0; i < notes.size(); ++i) {
    const ArrangementNote& note = notes[i];
    if (!in_section(note, spec.section_length_qn) || is_drum(note)) {
      continue;
    }
    const int octave = note.pitch + 12;
    if (octave > kMidiMax) {
      continue;
    }
    if (has_note(notes, octave, note.channel, note.start_qn) ||
        has_note(out->layer, octave, note.channel, note.start_qn)) {
      continue;
    }
    ArrangementNote doubled = note;
    doubled.pitch = octave;
    doubled.velocity = clamp_velocity((note.velocity * 3) / 4);
    doubled.channel = 0;
    doubled.source_index = static_cast<int>(i);
    out->layer.push_back(doubled);
  }
}

void compile_remove_layer(const std::vector<ArrangementNote>& notes, const ArrangementSpec& spec,
                          ArrangementDelta* out) {
  for (std::size_t i = 0; i < notes.size(); ++i) {
    const ArrangementNote& note = notes[i];
    if (!in_section(note, spec.section_length_qn) || is_drum(note) || note.pitch < 12) {
      continue;
    }
    if (has_note(notes, note.pitch - 12, note.channel, note.start_qn)) {
      out->delete_indices.push_back(i);
    }
  }
  sort_unique_indices(&out->delete_indices);
}

void compile_transition(const ArrangementSpec& spec, ArrangementDelta* out) {
  const double bar_qn = qn_per_bar(spec.time_signature);
  const double trans_qn = spec.transition_bars * bar_qn;
  out->transition_length_qn = trans_qn;
  if (trans_qn <= 0.0) {
    return;
  }
  const double step = 0.25;
  for (double t = 0.0; t < trans_qn - 1e-9; t += step) {
    const double pos = trans_qn > 0.0 ? t / trans_qn : 0.0;
    ArrangementNote snare;
    snare.pitch = kArrangementSnare;
    snare.velocity = clamp_velocity(36 + static_cast<int>(std::lround(pos * 80.0 * spec.amount / 0.6)));
    snare.channel = 9;
    snare.start_qn = t;
    snare.length_qn = 0.12;
    out->transition.push_back(snare);
  }
  ArrangementNote kick;
  kick.pitch = kArrangementKick;
  kick.velocity = 110;
  kick.channel = 9;
  kick.start_qn = std::max(0.0, trans_qn - 0.5);
  kick.length_qn = 0.4;
  out->transition.push_back(kick);
}

}  // namespace

std::string normalize_layer_role(const std::string& role) {
  const std::string value = slug(role);
  if (value.empty() || value == "double" || value == "doubling" || value == "octave") {
    return "double";
  }
  if (value == "pad" || value == "pads" || value == "layer") {
    return "pad";
  }
  return value;
}

std::optional<ArrangementTransform> arrangement_transform_from_name(const std::string& name) {
  const std::string value = slug(name);
  if (value == "increase_energy" || value == "increaseenergy" || value == "bigger" ||
      value == "increase_section_energy") {
    return ArrangementTransform::IncreaseEnergy;
  }
  if (value == "decrease_energy" || value == "decreaseenergy" || value == "smaller" ||
      value == "decrease_section_energy") {
    return ArrangementTransform::DecreaseEnergy;
  }
  if (value == "duplicate_with_variation" || value == "duplicate" || value == "duplicate_section") {
    return ArrangementTransform::DuplicateWithVariation;
  }
  if (value == "add_layer" || value == "addlayer") {
    return ArrangementTransform::AddLayer;
  }
  if (value == "remove_layer" || value == "removelayer") {
    return ArrangementTransform::RemoveLayer;
  }
  if (value == "add_transition" || value == "addtransition" || value == "transition") {
    return ArrangementTransform::AddTransition;
  }
  return std::nullopt;
}

const char* arrangement_transform_name(ArrangementTransform transform) {
  switch (transform) {
    case ArrangementTransform::IncreaseEnergy:
      return "increase_energy";
    case ArrangementTransform::DecreaseEnergy:
      return "decrease_energy";
    case ArrangementTransform::DuplicateWithVariation:
      return "duplicate_with_variation";
    case ArrangementTransform::AddLayer:
      return "add_layer";
    case ArrangementTransform::RemoveLayer:
      return "remove_layer";
    case ArrangementTransform::AddTransition:
      return "add_transition";
  }
  return "unknown";
}

std::string arrangement_undo_label(ArrangementTransform transform) {
  switch (transform) {
    case ArrangementTransform::IncreaseEnergy:
      return "AI: Increase section energy";
    case ArrangementTransform::DecreaseEnergy:
      return "AI: Decrease section energy";
    case ArrangementTransform::DuplicateWithVariation:
      return "AI: Duplicate section";
    case ArrangementTransform::AddLayer:
      return "AI: Add section layer";
    case ArrangementTransform::RemoveLayer:
      return "AI: Remove section layer";
    case ArrangementTransform::AddTransition:
      return "AI: Add transition";
  }
  return "AI: Transform section";
}

std::string validate_arrangement_spec(const ArrangementSpec& spec) {
  if (!std::isfinite(spec.amount) || spec.amount < 0.01 || spec.amount > 1.0) {
    return "transform_section.amount must be between 0.01 and 1.0.";
  }
  if (!std::isfinite(spec.section_length_qn) || spec.section_length_qn < 0.001) {
    return "section length must be positive.";
  }
  if (!std::isfinite(spec.transition_bars) || spec.transition_bars < 0.25 || spec.transition_bars > 8.0) {
    return "transform_section.bars must be between 0.25 and 8.0.";
  }
  const std::string role = spec.layer_role.empty() ? "double" : spec.layer_role;
  if (role != "double" && role != "pad") {
    return "transform_section.layerRole must be double or pad.";
  }
  return {};
}

bool compile_arrangement(const std::vector<ArrangementNote>& section_notes, const ArrangementSpec& spec,
                         ArrangementDelta* out) {
  if (!out) {
    return false;
  }
  *out = ArrangementDelta{};
  const std::string error = validate_arrangement_spec(spec);
  if (!error.empty()) {
    out->error = error;
    return false;
  }

  switch (spec.transform) {
    case ArrangementTransform::IncreaseEnergy:
      compile_increase(section_notes, spec, out);
      break;
    case ArrangementTransform::DecreaseEnergy:
      compile_decrease(section_notes, spec, out);
      break;
    case ArrangementTransform::DuplicateWithVariation:
      compile_duplicate(section_notes, spec, out);
      break;
    case ArrangementTransform::AddLayer:
      compile_layer(section_notes, spec, out);
      break;
    case ArrangementTransform::RemoveLayer:
      compile_remove_layer(section_notes, spec, out);
      break;
    case ArrangementTransform::AddTransition:
      compile_transition(spec, out);
      break;
  }
  return true;
}

}  // namespace rpos
