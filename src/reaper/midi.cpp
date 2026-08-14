#include "reaper/midi.h"

#include "reaper/ids.h"
#include "reaper/items.h"
#include "reaper/project.h"
#include "reaper/undo.h"
#include "timeline/reaper_map.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <cctype>
#include <cmath>
#include <map>
#include <sstream>
#include <utility>

namespace rpos {
namespace {

constexpr double kPpqMatchEpsilon = 0.6;

bool midi_api_ready() {
  return MIDI_CountEvts && MIDI_GetNote && MIDI_InsertNote && MIDI_DeleteNote && MIDI_SetNote &&
         MIDI_Sort && MIDI_GetPPQPosFromProjTime && MIDI_GetProjTimeFromPPQPos &&
         MIDI_GetProjQNFromPPQPos && GetActiveTake;
}

bool take_is_midi(MediaItem_Take* take) {
  if (!take || !GetMediaItemTake_Source || !GetMediaSourceType) {
    return false;
  }
  PCM_source* source = GetMediaItemTake_Source(take);
  if (!source) {
    return false;
  }
  char typebuf[64];
  typebuf[0] = '\0';
  GetMediaSourceType(source, typebuf, static_cast<int>(sizeof(typebuf)));
  std::string lowered(typebuf);
  for (char& ch : lowered) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return lowered.compare(0, 4, "midi") == 0;
}

MediaItem_Take* midi_take_for_item(MediaItem* item) {
  if (!item || !GetActiveTake) {
    return nullptr;
  }
  MediaItem_Take* take = GetActiveTake(item);
  if (!take || !take_is_midi(take)) {
    return nullptr;
  }
  return take;
}

std::string make_note_id(double start_ppq, int pitch, int channel, int occurrence) {
  std::ostringstream os;
  os << "note_" << std::llround(start_ppq) << "_" << pitch << "_" << channel;
  if (occurrence > 1) {
    os << "_" << occurrence;
  }
  return os.str();
}

MidiNoteInfo inspect_note(MediaItem_Take* take, const std::string& item_id, int index) {
  MidiNoteInfo info;
  info.item_id = item_id;
  info.index = index;
  bool selected = false;
  bool muted = false;
  double start_ppq = 0.0;
  double end_ppq = 0.0;
  int chan = 0;
  int pitch = 0;
  int vel = 0;
  if (!MIDI_GetNote(take, index, &selected, &muted, &start_ppq, &end_ppq, &chan, &pitch, &vel)) {
    return info;
  }
  info.selected = selected;
  info.muted = muted;
  info.start_ppq = start_ppq;
  info.end_ppq = end_ppq;
  info.channel = chan;
  info.pitch = pitch;
  info.velocity = vel;
  info.start_seconds = MIDI_GetProjTimeFromPPQPos(take, start_ppq);
  const double end_seconds = MIDI_GetProjTimeFromPPQPos(take, end_ppq);
  info.length_seconds = end_seconds - info.start_seconds;
  info.start_qn = MIDI_GetProjQNFromPPQPos(take, start_ppq);
  info.length_qn = MIDI_GetProjQNFromPPQPos(take, end_ppq) - info.start_qn;
  info.start = project_seconds_to_musical(info.start_seconds);
  info.end = project_seconds_to_musical(end_seconds);
  return info;
}

std::vector<MidiNoteInfo> list_take_notes(MediaItem_Take* take, const std::string& item_id) {
  std::vector<MidiNoteInfo> notes;
  if (!take || !MIDI_CountEvts) {
    return notes;
  }
  int note_count = 0;
  int cc_count = 0;
  int text_count = 0;
  MIDI_CountEvts(take, &note_count, &cc_count, &text_count);
  notes.reserve(static_cast<std::size_t>(note_count));
  std::map<std::string, int> seen;
  for (int i = 0; i < note_count; ++i) {
    MidiNoteInfo info = inspect_note(take, item_id, i);
    const std::string key = make_note_id(info.start_ppq, info.pitch, info.channel, 1);
    const int occurrence = ++seen[key];
    info.id = make_note_id(info.start_ppq, info.pitch, info.channel, occurrence);
    notes.push_back(std::move(info));
  }
  return notes;
}

void commit_midi_change(MediaItem* item, MediaItem_Take* take, const char* label) {
  if (take && MIDI_Sort) {
    MIDI_Sort(take);
  }
  if (item && UpdateItemInProject) {
    UpdateItemInProject(item);
  }
  refresh_reaper_ui();
  commit_item_undo(label, item);
}

int find_note_index(const std::vector<MidiNoteInfo>& notes, const std::string& note_id) {
  for (const MidiNoteInfo& note : notes) {
    if (note.id == note_id) {
      return note.index;
    }
  }
  return -1;
}

}  // namespace

std::vector<MidiNoteInfo> list_item_notes(const std::string& item_id) {
  MediaItem* item = find_item_by_id(item_id);
  MediaItem_Take* take = midi_take_for_item(item);
  if (!take || !midi_api_ready()) {
    return {};
  }
  return list_take_notes(take, item_id);
}

std::optional<MidiNoteInfo> find_item_note(const std::string& item_id, const std::string& note_id) {
  for (MidiNoteInfo& note : list_item_notes(item_id)) {
    if (note.id == note_id) {
      return note;
    }
  }
  return std::nullopt;
}

std::optional<MidiNoteInfo> insert_midi_note(
    const std::string& item_id,
    int pitch,
    int velocity,
    int channel,
    double start_seconds,
    double length_seconds) {
  MediaItem* item = find_item_by_id(item_id);
  MediaItem_Take* take = midi_take_for_item(item);
  if (!item || !take || !midi_api_ready()) {
    return std::nullopt;
  }

  double start_ppq = MIDI_GetPPQPosFromProjTime(take, start_seconds);
  double end_ppq = MIDI_GetPPQPosFromProjTime(take, start_seconds + length_seconds);
  if (end_ppq <= start_ppq) {
    end_ppq = start_ppq + 1.0;
  }

  if (!undo_group_active() && CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  const bool ok = MIDI_InsertNote(take, false, false, start_ppq, end_ppq, channel, pitch, velocity, nullptr);
  if (!ok) {
    return std::nullopt;
  }
  commit_midi_change(item, take, "AI: Insert MIDI note");

  std::optional<MidiNoteInfo> best;
  double best_delta = 1e9;
  for (MidiNoteInfo& note : list_take_notes(take, item_id)) {
    if (note.pitch != pitch || note.channel != channel) {
      continue;
    }
    const double delta = std::abs(note.start_ppq - start_ppq);
    if (delta < best_delta) {
      best_delta = delta;
      best = std::move(note);
    }
  }
  if (!best || best_delta > kPpqMatchEpsilon) {
    return std::nullopt;
  }
  return best;
}

bool delete_midi_note(const std::string& item_id, const std::string& note_id) {
  MediaItem* item = find_item_by_id(item_id);
  MediaItem_Take* take = midi_take_for_item(item);
  if (!item || !take || !midi_api_ready()) {
    return false;
  }
  const int index = find_note_index(list_take_notes(take, item_id), note_id);
  if (index < 0) {
    return false;
  }
  if (!undo_group_active() && CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  if (!MIDI_DeleteNote(take, index)) {
    return false;
  }
  commit_midi_change(item, take, "AI: Delete MIDI note");
  return true;
}

std::optional<MidiNoteInfo> move_midi_note(
    const std::string& item_id,
    const std::string& note_id,
    double start_seconds,
    double length_seconds) {
  MediaItem* item = find_item_by_id(item_id);
  MediaItem_Take* take = midi_take_for_item(item);
  if (!item || !take || !midi_api_ready()) {
    return std::nullopt;
  }
  const int index = find_note_index(list_take_notes(take, item_id), note_id);
  if (index < 0) {
    return std::nullopt;
  }
  MidiNoteInfo before = inspect_note(take, item_id, index);

  double start_ppq = MIDI_GetPPQPosFromProjTime(take, start_seconds);
  double end_ppq = MIDI_GetPPQPosFromProjTime(take, start_seconds + length_seconds);
  if (end_ppq <= start_ppq) {
    end_ppq = start_ppq + 1.0;
  }

  if (!undo_group_active() && CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  if (!MIDI_SetNote(take, index, nullptr, nullptr, &start_ppq, &end_ppq, nullptr, nullptr, nullptr, nullptr)) {
    return std::nullopt;
  }
  commit_midi_change(item, take, "AI: Move MIDI note");

  std::optional<MidiNoteInfo> best;
  double best_delta = 1e9;
  for (MidiNoteInfo& note : list_take_notes(take, item_id)) {
    if (note.pitch != before.pitch || note.channel != before.channel) {
      continue;
    }
    const double delta = std::abs(note.start_ppq - start_ppq);
    if (delta < best_delta) {
      best_delta = delta;
      best = std::move(note);
    }
  }
  if (!best || best_delta > kPpqMatchEpsilon) {
    return std::nullopt;
  }
  return best;
}

std::optional<MidiNoteInfo> set_midi_velocity(
    const std::string& item_id,
    const std::string& note_id,
    int velocity) {
  MediaItem* item = find_item_by_id(item_id);
  MediaItem_Take* take = midi_take_for_item(item);
  if (!item || !take || !midi_api_ready()) {
    return std::nullopt;
  }
  const int index = find_note_index(list_take_notes(take, item_id), note_id);
  if (index < 0) {
    return std::nullopt;
  }

  if (!undo_group_active() && CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  if (!MIDI_SetNote(take, index, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &velocity, nullptr)) {
    return std::nullopt;
  }
  commit_midi_change(item, take, "AI: Set MIDI velocity");
  return find_item_note(item_id, note_id);
}

}  // namespace rpos
