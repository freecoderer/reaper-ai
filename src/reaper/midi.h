#pragma once

#include "timeline/convert.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct MidiNoteInfo {
  std::string id;
  std::string item_id;
  int index = -1;
  int pitch = 0;
  int velocity = 0;
  int channel = 0;
  bool muted = false;
  bool selected = false;
  double start_seconds = 0.0;
  double length_seconds = 0.0;
  double start_qn = 0.0;
  double length_qn = 0.0;
  double start_ppq = 0.0;
  double end_ppq = 0.0;
  MusicalPosition start;
  MusicalPosition end;
};

std::vector<MidiNoteInfo> list_item_notes(const std::string& item_id);
std::optional<MidiNoteInfo> find_item_note(const std::string& item_id, const std::string& note_id);
std::optional<MidiNoteInfo> insert_midi_note(
    const std::string& item_id,
    int pitch,
    int velocity,
    int channel,
    double start_seconds,
    double length_seconds);
bool delete_midi_note(const std::string& item_id, const std::string& note_id);
std::optional<MidiNoteInfo> move_midi_note(
    const std::string& item_id,
    const std::string& note_id,
    double start_seconds,
    double length_seconds);
std::optional<MidiNoteInfo> set_midi_velocity(
    const std::string& item_id,
    const std::string& note_id,
    int velocity);

}  // namespace rpos
