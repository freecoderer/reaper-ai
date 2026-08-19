#include "commands/validator.h"

#include "commands/refs.h"
#include "commands/section_type.h"
#include "music/progression.h"
#include "production/accompaniment.h"
#include "production/arrangement.h"
#include "production/midi_part.h"
#include "production/mixing.h"
#include "production/mastering.h"
#include "production/sound_design.h"
#include "production/automation.h"
#include "protocol/json_codec.h"
#include "timeline/convert.h"

#include <cctype>
#include <cmath>
#include <cstring>
#include <string>

namespace rpos {

namespace {

constexpr std::size_t kMaxTrackNameBytes = 256;
constexpr std::size_t kMaxTrackIdBytes = 80;
constexpr std::size_t kMaxItemIdBytes = 80;
constexpr std::size_t kMaxNoteIdBytes = 80;
constexpr std::size_t kMaxIndexIdBytes = 24;
constexpr std::size_t kMaxInstructionBytes = 512;
constexpr std::size_t kMaxPathBytes = 512;
constexpr std::size_t kMaxJobTextBytes = 100000;
constexpr std::size_t kMaxQueryBytes = 256;
constexpr std::size_t kMaxIdentBytes = 512;
constexpr std::size_t kMaxTransactionCommands = 32;
constexpr double kMinVolume = 0.0;
constexpr double kMaxVolume = 4.0;
constexpr double kMinPan = -1.0;
constexpr double kMaxPan = 1.0;
constexpr double kMinTimeSeconds = 0.0;
constexpr double kMaxTimeSeconds = 86400.0;
constexpr double kMinLengthSeconds = 0.001;
constexpr double kMinMusicalLength = 0.001;
constexpr double kMaxMusicalLength = 10000.0;
constexpr int kMinBar = 1;
constexpr int kMaxBar = 100000;
constexpr int kMinBeat = 1;
constexpr int kMaxBeat = 64;
constexpr int kMinTick = 0;
constexpr int kMaxTick = kPpq * 4;
constexpr double kMinTempoBpm = 1.0;
constexpr double kMaxTempoBpm = 960.0;
constexpr int kMinPitch = 0;
constexpr int kMaxPitch = 127;
constexpr int kMinVelocity = 1;
constexpr int kMaxVelocity = 127;
constexpr int kMinChannel = 0;
constexpr int kMaxChannel = 15;

bool contains_nul(const std::string& value) {
  return value.find('\0') != std::string::npos;
}

bool valid_track_name(const std::string& name) {
  return !name.empty() && name.size() <= kMaxTrackNameBytes && !contains_nul(name);
}

bool valid_prefixed_id(const std::string& id, const char* prefix, std::size_t min_size, std::size_t max_size) {
  const std::size_t prefix_len = std::strlen(prefix);
  return id.size() >= min_size && id.size() <= max_size && !contains_nul(id) &&
         id.compare(0, prefix_len, prefix) == 0;
}

bool valid_track_id(const std::string& track_id) {
  return valid_prefixed_id(track_id, "track_", 7, kMaxTrackIdBytes);
}

bool valid_section_id(const std::string& section_id) {
  return valid_prefixed_id(section_id, "section_", 9, kMaxTrackIdBytes);
}

bool valid_item_id(const std::string& item_id) {
  return valid_prefixed_id(item_id, "item_", 6, kMaxItemIdBytes);
}

bool valid_fx_id(const std::string& fx_id) {
  return valid_prefixed_id(fx_id, "fx_", 4, kMaxTrackIdBytes);
}

bool valid_plugin_id(const std::string& plugin_id) {
  return valid_prefixed_id(plugin_id, "plugin_", 8, kMaxTrackIdBytes);
}

bool valid_wav_path(const std::string& path) {
  if (path.empty() || path.size() > kMaxPathBytes || contains_nul(path)) {
    return false;
  }
  if (path.size() < 4) {
    return false;
  }
  const std::size_t n = path.size();
  return (path[n - 4] == '.') &&
         (path[n - 3] == 'w' || path[n - 3] == 'W') &&
         (path[n - 2] == 'a' || path[n - 2] == 'A') &&
         (path[n - 1] == 'v' || path[n - 1] == 'V');
}

bool valid_index_id(const std::string& id, const char* prefix) {
  const std::size_t prefix_len = std::strlen(prefix);
  if (id.size() <= prefix_len || id.size() > kMaxIndexIdBytes || contains_nul(id) ||
      id.compare(0, prefix_len, prefix) != 0) {
    return false;
  }
  for (std::size_t i = prefix_len; i < id.size(); ++i) {
    if (id[i] < '0' || id[i] > '9') {
      return false;
    }
  }
  return true;
}

bool valid_note_id(const std::string& note_id) {
  if (!valid_prefixed_id(note_id, "note_", 8, kMaxNoteIdBytes)) {
    return false;
  }
  int groups = 0;
  std::size_t i = 5;
  while (i < note_id.size()) {
    if (note_id[i] < '0' || note_id[i] > '9') {
      return false;
    }
    while (i < note_id.size() && note_id[i] >= '0' && note_id[i] <= '9') {
      ++i;
    }
    ++groups;
    if (i == note_id.size()) {
      break;
    }
    if (note_id[i] != '_') {
      return false;
    }
    ++i;
    if (i == note_id.size()) {
      return false;
    }
  }
  return groups >= 3 && groups <= 4;
}

bool valid_time(const std::optional<double>& value) {
  return value.has_value() && std::isfinite(*value) && *value >= kMinTimeSeconds && *value <= kMaxTimeSeconds;
}

bool valid_length(const std::optional<double>& value) {
  return value.has_value() && std::isfinite(*value) && *value >= kMinLengthSeconds && *value <= kMaxTimeSeconds;
}

bool valid_musical_length(const std::optional<double>& value) {
  return value.has_value() && std::isfinite(*value) && *value >= kMinMusicalLength && *value <= kMaxMusicalLength;
}

bool has_musical_start(const TimeSpec& spec) {
  return spec.start.bar.has_value();
}

bool has_seconds_start(const TimeSpec& spec) {
  return spec.start_seconds.has_value();
}

int length_field_count(const TimeSpec& spec) {
  int count = 0;
  if (spec.length_seconds.has_value()) {
    ++count;
  }
  if (spec.length_beats.has_value()) {
    ++count;
  }
  if (spec.length_qn.has_value()) {
    ++count;
  }
  if (spec.length_bars.has_value()) {
    ++count;
  }
  return count;
}

DecodeResult fail(const Command& command, const char* message) {
  return DecodeResult{
      false, {}, make_error(command.request_id, kErrorValidation, message)};
}

const char* validate_time_spec(const TimeSpec& spec, bool require_start, bool require_length) {
  const bool musical = has_musical_start(spec);
  const bool seconds = has_seconds_start(spec);
  if (musical && seconds) {
    return "provide either start {bar,beat,tick} or startSeconds, not both.";
  }
  if (require_start && !musical && !seconds) {
    return "start {bar,beat,tick} or startSeconds is required.";
  }
  if (seconds && !valid_time(spec.start_seconds)) {
    return "startSeconds must be between 0.0 and 86400.0.";
  }
  if (musical) {
    if (*spec.start.bar < kMinBar || *spec.start.bar > kMaxBar) {
      return "start.bar must be between 1 and 100000.";
    }
    if (spec.start.beat.has_value() &&
        (*spec.start.beat < kMinBeat || *spec.start.beat > kMaxBeat)) {
      return "start.beat must be between 1 and 64.";
    }
    if (spec.start.tick.has_value() &&
        (*spec.start.tick < kMinTick || *spec.start.tick > kMaxTick)) {
      return "start.tick must be between 0 and 3840 (960 PPQ per quarter note).";
    }
  }

  const int lengths = length_field_count(spec);
  if (lengths > 1) {
    return "provide only one of lengthSeconds, lengthBeats, lengthQn, or lengthBars.";
  }
  if (require_length && lengths == 0) {
    return "lengthSeconds, lengthBeats, lengthQn, or lengthBars is required.";
  }
  if (spec.length_seconds.has_value() && !valid_length(spec.length_seconds)) {
    return "lengthSeconds must be between 0.001 and 86400.0.";
  }
  if (spec.length_beats.has_value() && !valid_musical_length(spec.length_beats)) {
    return "lengthBeats must be between 0.001 and 10000.0.";
  }
  if (spec.length_qn.has_value() && !valid_musical_length(spec.length_qn)) {
    return "lengthQn must be between 0.001 and 10000.0.";
  }
  if (spec.length_bars.has_value() && !valid_musical_length(spec.length_bars)) {
    return "lengthBars must be between 0.001 and 10000.0.";
  }
  return nullptr;
}

const char* validate_mix_target(const MixTargetParams& params, const char* prefix) {
  MixTargetParams target = params;
  if (target.scope.empty()) {
    if (!target.section_id.empty() || !target.section_type.empty()) {
      target.scope = "section";
    } else if (target.end_seconds.has_value() || has_musical_start(target.time) || has_seconds_start(target.time) ||
               length_field_count(target.time) > 0) {
      target.scope = "range";
    } else {
      target.scope = "entire";
    }
  }
  if (target.scope != "entire" && target.scope != "range" && target.scope != "section" &&
      target.scope != "selection") {
    return "mix scope must be entire, range, section, or selection.";
  }
  if (target.occurrence.has_value() &&
      (*target.occurrence != -1 && (*target.occurrence < 1 || *target.occurrence > 32))) {
    return "mix occurrence must be -1 (last) or 1-32.";
  }
  if (target.scope == "section") {
    if (target.section_id.empty() && target.section_type.empty()) {
      return "section mix target requires sectionId or sectionType.";
    }
    if (!target.section_id.empty() && !valid_section_id(target.section_id)) {
      return "mix sectionId must be a section_... identifier.";
    }
    if (!target.section_type.empty() && !normalize_section_type(target.section_type)) {
      return "mix sectionType must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.";
    }
    return nullptr;
  }
  if (target.scope == "range") {
    const bool has_end = target.end_seconds.has_value();
    const bool has_length = length_field_count(target.time) > 0;
    if (has_end && has_length) {
      return "range mix target cannot combine endSeconds with a length field.";
    }
    if (has_end) {
      if (!has_musical_start(target.time) && !has_seconds_start(target.time)) {
        return "range mix target with endSeconds requires start or startSeconds.";
      }
      if (const char* error = validate_time_spec(target.time, true, false)) {
        return error;
      }
      if (!valid_time(target.end_seconds)) {
        return "endSeconds must be between 0.0 and 86400.0.";
      }
      if (target.time.start_seconds.has_value() &&
          *target.end_seconds - *target.time.start_seconds < kMinLengthSeconds) {
        return "endSeconds must be greater than startSeconds.";
      }
      return nullptr;
    }
    if (const char* error = validate_time_spec(target.time, true, true)) {
      return error;
    }
    return nullptr;
  }
  (void)prefix;
  return nullptr;
}

}  // namespace

DecodeResult validate_command(const Command& command) {
  if (command.request_id.empty()) {
    return DecodeResult{false, {}, make_error("", kErrorInvalidRequest, "requestId must be a non-empty string.")};
  }

  switch (command.type) {
    case CommandType::Ping:
    case CommandType::GetProjectState:
    case CommandType::Undo:
    case CommandType::Redo:
    case CommandType::Stop:
    case CommandType::GetHistory:
    case CommandType::GetSelectedContext:
      return DecodeResult{true, command, {}};
    case CommandType::Play:
      if (command.play.start_seconds.has_value()) {
        const double start = *command.play.start_seconds;
        if (!std::isfinite(start) || start < 0.0 || start > 86400.0) {
          return fail(command, "play.startSeconds must be a finite number in 0–86400.");
        }
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateTrack:
      if (!valid_track_name(command.create_track.name)) {
        return fail(command, "create_track.name must be 1-256 characters without NUL.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::RenameTrack:
      if (!valid_track_id(command.rename_track.track_id)) {
        return fail(command, "rename_track.trackId must be a track_... identifier.");
      }
      if (!valid_track_name(command.rename_track.name)) {
        return fail(command, "rename_track.name must be 1-256 characters without NUL.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteTrack:
      if (!valid_track_id(command.delete_track.track_id)) {
        return fail(command, "delete_track.trackId must be a track_... identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::SetTrackVolume:
      if (!valid_track_id(command.set_track_volume.track_id)) {
        return fail(command, "set_track_volume.trackId must be a track_... identifier.");
      }
      if (!command.set_track_volume.volume.has_value()) {
        return fail(command, "set_track_volume.volume is required.");
      }
      if (*command.set_track_volume.volume < kMinVolume || *command.set_track_volume.volume > kMaxVolume) {
        return fail(command, "set_track_volume.volume must be between 0.0 and 4.0 (1.0 = 0 dB).");
      }
      return DecodeResult{true, command, {}};
    case CommandType::SetTrackPan:
      if (!valid_track_id(command.set_track_pan.track_id)) {
        return fail(command, "set_track_pan.trackId must be a track_... identifier.");
      }
      if (!command.set_track_pan.pan.has_value()) {
        return fail(command, "set_track_pan.pan is required.");
      }
      if (*command.set_track_pan.pan < kMinPan || *command.set_track_pan.pan > kMaxPan) {
        return fail(command, "set_track_pan.pan must be between -1.0 and 1.0.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateMarker:
      if (!valid_track_name(command.create_marker.name)) {
        return fail(command, "create_marker.name must be 1-256 characters without NUL.");
      }
      if (!valid_time(command.create_marker.position_seconds)) {
        return fail(command, "create_marker.positionSeconds must be between 0.0 and 86400.0.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteMarker:
      if (!valid_index_id(command.delete_marker.marker_id, "marker_")) {
        return fail(command, "delete_marker.markerId must be a marker_<index> identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateRegion:
      if (!valid_track_name(command.create_region.name)) {
        return fail(command, "create_region.name must be 1-256 characters without NUL.");
      }
      if (!valid_time(command.create_region.start_seconds)) {
        return fail(command, "create_region.startSeconds must be between 0.0 and 86400.0.");
      }
      if (!valid_time(command.create_region.end_seconds)) {
        return fail(command, "create_region.endSeconds must be between 0.0 and 86400.0.");
      }
      if (*command.create_region.end_seconds - *command.create_region.start_seconds < kMinLengthSeconds) {
        return fail(command, "create_region.endSeconds must be greater than startSeconds.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteRegion:
      if (!valid_index_id(command.delete_region.region_id, "region_")) {
        return fail(command, "delete_region.regionId must be a region_<index> identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateMidiItem:
      if (!valid_track_id(command.create_midi_item.track_id)) {
        return fail(command, "create_midi_item.trackId must be a track_... identifier.");
      }
      if (const char* error = validate_time_spec(command.create_midi_item.time, true, true)) {
        return fail(command, error);
      }
      return DecodeResult{true, command, {}};
    case CommandType::InsertMidiNote:
      if (!valid_item_id(command.insert_midi_note.item_id)) {
        return fail(command, "insert_midi_note.itemId must be an item_... identifier.");
      }
      if (!command.insert_midi_note.pitch.has_value() || *command.insert_midi_note.pitch < kMinPitch ||
          *command.insert_midi_note.pitch > kMaxPitch) {
        return fail(command, "insert_midi_note.pitch must be an integer 0-127.");
      }
      if (command.insert_midi_note.velocity.has_value() &&
          (*command.insert_midi_note.velocity < kMinVelocity ||
           *command.insert_midi_note.velocity > kMaxVelocity)) {
        return fail(command, "insert_midi_note.velocity must be an integer 1-127.");
      }
      if (command.insert_midi_note.channel.has_value() &&
          (*command.insert_midi_note.channel < kMinChannel ||
           *command.insert_midi_note.channel > kMaxChannel)) {
        return fail(command, "insert_midi_note.channel must be an integer 0-15.");
      }
      if (const char* error = validate_time_spec(command.insert_midi_note.time, true, true)) {
        return fail(command, error);
      }
      return DecodeResult{true, command, {}};
    case CommandType::GetMidiNotes:
      if (!valid_item_id(command.get_midi_notes.item_id)) {
        return fail(command, "get_midi_notes.itemId must be an item_... identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteMidiNote:
      if (!valid_item_id(command.delete_midi_note.item_id)) {
        return fail(command, "delete_midi_note.itemId must be an item_... identifier.");
      }
      if (!valid_note_id(command.delete_midi_note.note_id)) {
        return fail(command, "delete_midi_note.noteId must be a note_<ppq>_<pitch>_<channel> identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::MoveMidiNote:
      if (!valid_item_id(command.move_midi_note.item_id)) {
        return fail(command, "move_midi_note.itemId must be an item_... identifier.");
      }
      if (!valid_note_id(command.move_midi_note.note_id)) {
        return fail(command, "move_midi_note.noteId must be a note_<ppq>_<pitch>_<channel> identifier.");
      }
      if (!has_musical_start(command.move_midi_note.time) && !has_seconds_start(command.move_midi_note.time) &&
          length_field_count(command.move_midi_note.time) == 0) {
        return fail(command, "move_midi_note requires a new start and/or length.");
      }
      if (const char* error = validate_time_spec(command.move_midi_note.time, false, false)) {
        return fail(command, error);
      }
      return DecodeResult{true, command, {}};
    case CommandType::SetMidiVelocity:
      if (!valid_item_id(command.set_midi_velocity.item_id)) {
        return fail(command, "set_midi_velocity.itemId must be an item_... identifier.");
      }
      if (!valid_note_id(command.set_midi_velocity.note_id)) {
        return fail(command, "set_midi_velocity.noteId must be a note_<ppq>_<pitch>_<channel> identifier.");
      }
      if (!command.set_midi_velocity.velocity.has_value() ||
          *command.set_midi_velocity.velocity < kMinVelocity ||
          *command.set_midi_velocity.velocity > kMaxVelocity) {
        return fail(command, "set_midi_velocity.velocity must be an integer 1-127.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateSection:
      if (!valid_track_name(command.create_section.name)) {
        return fail(command, "create_section.name must be 1-256 characters without NUL.");
      }
      if (!command.create_section.section_type.empty() &&
          !normalize_section_type(command.create_section.section_type)) {
        return fail(
            command,
            "create_section.type must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.");
      }
      if (const char* error = validate_time_spec(command.create_section.time, true, true)) {
        return fail(command, error);
      }
      return DecodeResult{true, command, {}};
    case CommandType::UpdateSection: {
      const UpdateSectionParams& params = command.update_section;
      if (!valid_section_id(params.section_id)) {
        return fail(command, "update_section.sectionId must be a section_... identifier.");
      }
      if (!params.name.empty() && !valid_track_name(params.name)) {
        return fail(command, "update_section.name must be 1-256 characters without NUL.");
      }
      if (!params.section_type.empty() && !normalize_section_type(params.section_type)) {
        return fail(
            command,
            "update_section.type must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.");
      }
      const bool has_time = has_musical_start(params.time) || has_seconds_start(params.time) ||
                            length_field_count(params.time) > 0;
      if (params.name.empty() && params.section_type.empty() && !has_time) {
        return fail(command, "update_section requires name, type, and/or a time range.");
      }
      if (has_time) {
        if (const char* error = validate_time_spec(params.time, false, false)) {
          return fail(command, error);
        }
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::DeleteSection:
      if (!valid_section_id(command.delete_section.section_id)) {
        return fail(command, "delete_section.sectionId must be a section_... identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::ExecuteTransaction: {
      const std::string& instruction = command.execute_transaction.instruction;
      if (instruction.empty() || instruction.size() > kMaxInstructionBytes || contains_nul(instruction)) {
        return fail(command, "execute_transaction.instruction must be 1-512 characters without NUL.");
      }
      if (command.execute_transaction.commands.empty() ||
          command.execute_transaction.commands.size() > kMaxTransactionCommands) {
        return fail(command, "execute_transaction.commands must contain 1-32 command objects.");
      }
      for (std::size_t i = 0; i < command.execute_transaction.commands.size(); ++i) {
        const nlohmann::json& nested = command.execute_transaction.commands[i];
        if (!nested.is_object()) {
          return fail(command, "execute_transaction.commands must contain command objects.");
        }
        nlohmann::json copy = nested;
        if (copy.contains("parameters")) {
          std::string ref_error;
          if (!subst_refs_for_validation(copy["parameters"], static_cast<int>(i), &ref_error)) {
            return fail(command, ("commands[" + std::to_string(i) + "]: " + ref_error).c_str());
          }
        }
        DecodeResult decoded = parse_command_object(command.request_id, copy);
        if (!decoded.ok) {
          const std::string message = decoded.error.error ? decoded.error.error->message : "invalid command.";
          return fail(command, ("commands[" + std::to_string(i) + "]: " + message).c_str());
        }
        if (command_forbidden_in_transaction(decoded.command.type)) {
          return fail(
              command,
              ("commands[" + std::to_string(i) + "]: " + command_type_name(decoded.command.type) +
               " cannot run inside execute_transaction.")
                  .c_str());
        }
        DecodeResult nested_ok = validate_command(decoded.command);
        if (!nested_ok.ok) {
          const std::string message = nested_ok.error.error ? nested_ok.error.error->message : "invalid command.";
          return fail(command, ("commands[" + std::to_string(i) + "]: " + message).c_str());
        }
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::CreateChordProgression: {
      const CreateChordProgressionParams& params = command.create_chord_progression;
      if (!params.track_id.empty() && !valid_track_id(params.track_id)) {
        return fail(command, "create_chord_progression.trackId must be a track_... identifier.");
      }
      const std::string track_name = params.track_name.empty() ? "AI Chords" : params.track_name;
      if (params.track_id.empty() && !valid_track_name(track_name)) {
        return fail(command, "create_chord_progression.trackName must be 1-256 characters without NUL.");
      }
      if (length_field_count(params.time) > 0) {
        return fail(
            command,
            "create_chord_progression uses bars, not lengthSeconds, lengthBeats, lengthQn, or lengthBars.");
      }
      const bool has_start = has_musical_start(params.time) || has_seconds_start(params.time);
      if (has_start) {
        if (const char* error = validate_time_spec(params.time, true, false)) {
          return fail(command, error);
        }
      }
      ProgressionSpec spec;
      spec.key = params.key;
      spec.mode = params.mode.empty() ? "major" : params.mode;
      spec.symbols = params.progression;
      spec.bars = params.bars.value_or(0.0);
      spec.octave = params.octave.value_or(4);
      spec.voicing = params.voicing.empty() ? "close" : params.voicing;
      spec.inversion = params.inversion.value_or(0);
      spec.voice_leading = params.voice_leading.value_or(true);
      spec.include_bass = params.include_bass.value_or(false);
      spec.velocity = params.velocity.value_or(96);
      spec.channel = params.channel.value_or(0);
      const std::string error = validate_progression_spec(spec);
      if (!error.empty()) {
        return fail(command, error.c_str());
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::SetTempo:
      if (!command.set_tempo.bpm.has_value() || !std::isfinite(*command.set_tempo.bpm) ||
          *command.set_tempo.bpm < kMinTempoBpm || *command.set_tempo.bpm > kMaxTempoBpm) {
        return fail(command, "set_tempo.bpm must be between 1.0 and 960.0.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::AnalyzeSource:
      if (!command.analyze_source.item_id.empty() && !valid_item_id(command.analyze_source.item_id)) {
        return fail(command, "analyze_source.itemId must be an item_... identifier.");
      }
      if (!command.analyze_source.track_id.empty() && !valid_track_id(command.analyze_source.track_id)) {
        return fail(command, "analyze_source.trackId must be a track_... identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::SelectItem:
      if (!valid_item_id(command.select_item.item_id)) {
        return fail(command, "select_item.itemId must be an item_... identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateAudioItem:
      if (!valid_track_id(command.create_audio_item.track_id)) {
        return fail(command, "create_audio_item.trackId must be a track_... identifier.");
      }
      if (!valid_wav_path(command.create_audio_item.path)) {
        return fail(command, "create_audio_item.path must be a .wav path of 1-512 characters.");
      }
      if (command.create_audio_item.start_seconds.has_value() &&
          (*command.create_audio_item.start_seconds < kMinTimeSeconds ||
           *command.create_audio_item.start_seconds > kMaxTimeSeconds ||
           !std::isfinite(*command.create_audio_item.start_seconds))) {
        return fail(command, "create_audio_item.startSeconds must be between 0.0 and 86400.0.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateAccompaniment: {
      if (!command.create_accompaniment.item_id.empty() &&
          !valid_item_id(command.create_accompaniment.item_id)) {
        return fail(command, "create_accompaniment.itemId must be an item_... identifier.");
      }
      if (!command.create_accompaniment.track_id.empty() &&
          !valid_track_id(command.create_accompaniment.track_id)) {
        return fail(command, "create_accompaniment.trackId must be a track_... identifier.");
      }
      if (!command.create_accompaniment.track_name.empty() &&
          !valid_track_name(command.create_accompaniment.track_name)) {
        return fail(command, "create_accompaniment.trackName must be 1-256 characters without NUL.");
      }
      AccompanimentSpec spec;
      spec.roles = command.create_accompaniment.roles;
      spec.density = command.create_accompaniment.density.value_or(kDefaultAccompanimentDensity);
      spec.track_name = command.create_accompaniment.track_name;
      const std::string error = validate_accompaniment_spec(spec);
      if (!error.empty()) {
        return fail(command, error.c_str());
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::CreateMidiPart: {
      const CreateMidiPartParams& params = command.create_midi_part;
      if (!params.track_id.empty() && !valid_track_id(params.track_id)) {
        return fail(command, "create_midi_part.trackId must be a track_... identifier.");
      }
      const std::string track_name =
          params.track_name.empty() ? default_track_name_for_midi_role(params.role) : params.track_name;
      if (params.track_id.empty() && !valid_track_name(track_name)) {
        return fail(command, "create_midi_part.trackName must be 1-256 characters without NUL.");
      }
      if (length_field_count(params.time) > 0) {
        return fail(
            command,
            "create_midi_part uses bars, not lengthSeconds, lengthBeats, lengthQn, or lengthBars.");
      }
      const bool has_start = has_musical_start(params.time) || has_seconds_start(params.time);
      if (has_start) {
        if (const char* error = validate_time_spec(params.time, true, false)) {
          return fail(command, error);
        }
      }
      MidiPartSpec spec;
      spec.role = params.role;
      spec.style = params.style.empty() ? kDefaultMidiPartStyle : params.style;
      spec.key = params.key;
      spec.mode = params.mode;
      spec.progression = params.progression;
      spec.bars = params.bars.value_or(kDefaultMidiPartBars);
      spec.octave = params.octave;
      spec.density = params.density;
      spec.track_name = params.track_name;
      const std::string error = validate_midi_part_spec(spec);
      if (!error.empty()) {
        return fail(command, error.c_str());
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::TransformSection: {
      const TransformSectionParams& params = command.transform_section;
      if (!arrangement_transform_from_name(params.transform)) {
        return fail(
            command,
            "transform_section.transform must be increase_energy, decrease_energy, "
            "duplicate_with_variation, add_layer, remove_layer, or add_transition.");
      }
      if (params.section_id.empty() && params.section_type.empty()) {
        return fail(command, "transform_section requires sectionId or sectionType.");
      }
      if (!params.section_id.empty() && !valid_section_id(params.section_id)) {
        return fail(command, "transform_section.sectionId must be a section_... identifier.");
      }
      if (!params.section_type.empty() && !normalize_section_type(params.section_type)) {
        return fail(
            command,
            "transform_section.sectionType must be intro, verse, pre_chorus, chorus, bridge, outro, or custom.");
      }
      if (params.occurrence.has_value() &&
          (*params.occurrence != -1 && (*params.occurrence < 1 || *params.occurrence > 32))) {
        return fail(command, "transform_section.occurrence must be -1 (last) or 1-32.");
      }
      if (params.amount.has_value() &&
          (!std::isfinite(*params.amount) || *params.amount < 0.01 || *params.amount > 1.0)) {
        return fail(command, "transform_section.amount must be between 0.01 and 1.0.");
      }
      if (params.bars.has_value() &&
          (!std::isfinite(*params.bars) || *params.bars < 0.25 || *params.bars > 8.0)) {
        return fail(command, "transform_section.bars must be between 0.25 and 8.0.");
      }
      if (!params.layer_role.empty()) {
        const std::string role = normalize_layer_role(params.layer_role);
        if (role != "double" && role != "pad") {
          return fail(command, "transform_section.layerRole must be double or pad.");
        }
      }
      if (!params.track_id.empty() && !valid_track_id(params.track_id)) {
        return fail(command, "transform_section.trackId must be a track_... identifier.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::ApplyMix: {
      const ApplyMixParams& params = command.apply_mix;
      if (!mix_intent_from_name(params.intent)) {
        return fail(
            command,
            "apply_mix.intent must be balance, adjust_eq, compress, set_pan, create_send, "
            "set_reverb, reduce_masking, move_backward, move_forward, or increase_clarity.");
      }
      if (!params.track_id.empty() && !valid_track_id(params.track_id)) {
        return fail(command, "apply_mix.trackId must be a track_... identifier.");
      }
      if (!params.other_track_id.empty() && !valid_track_id(params.other_track_id)) {
        return fail(command, "apply_mix.otherTrackId must be a track_... identifier.");
      }
      if (!params.dest_track_id.empty() && !valid_track_id(params.dest_track_id)) {
        return fail(command, "apply_mix.destTrackId must be a track_... identifier.");
      }
      if (!params.target.empty() && !valid_track_name(params.target)) {
        return fail(command, "apply_mix.target must be 1-256 characters without NUL.");
      }
      if (!params.other.empty() && !valid_track_name(params.other)) {
        return fail(command, "apply_mix.other must be 1-256 characters without NUL.");
      }
      if (!params.dest_name.empty() && !valid_track_name(params.dest_name)) {
        return fail(command, "apply_mix.destName must be 1-256 characters without NUL.");
      }
      MixSpec spec;
      spec.intent = *mix_intent_from_name(params.intent);
      spec.track_id = params.track_id;
      spec.target = params.target;
      spec.other_track_id = params.other_track_id;
      spec.other = params.other;
      spec.dest_track_id = params.dest_track_id;
      spec.dest_name = params.dest_name;
      spec.amount = params.amount.value_or(kDefaultMixAmount);
      spec.pan = params.pan;
      spec.gain_db = params.gain_db;
      spec.band = params.band;
      const std::string error = validate_mix_spec(spec, spec.intent != MixIntent::BalanceTracks);
      if (!error.empty()) {
        return fail(command, error.c_str());
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::GetInstalledPlugins: {
      const GetInstalledPluginsParams& params = command.get_installed_plugins;
      if (!params.query.empty() &&
          (params.query.size() > kMaxQueryBytes || contains_nul(params.query))) {
        return fail(command, "get_installed_plugins.query must be 1-256 characters without NUL.");
      }
      if (params.limit.has_value() && (*params.limit < 1 || *params.limit > 4096)) {
        return fail(command, "get_installed_plugins.limit must be between 1 and 4096.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::GetFxChain:
      if (!valid_track_id(command.fx_slot.track_id)) {
        return fail(command, "get_fx_chain.trackId must be a track_... identifier.");
      }
      return DecodeResult{true, command, {}};
    case CommandType::GetFxParameters:
    case CommandType::RemoveFx:
    case CommandType::EnableFx:
    case CommandType::DisableFx: {
      const char* prefix = command_type_name(command.type);
      if (!valid_track_id(command.fx_slot.track_id)) {
        return fail(command, (std::string(prefix) + ".trackId must be a track_... identifier.").c_str());
      }
      if (command.fx_slot.fx_id.empty() && !command.fx_slot.index.has_value()) {
        return fail(command, (std::string(prefix) + " requires fxId or index.").c_str());
      }
      if (!command.fx_slot.fx_id.empty() && !valid_fx_id(command.fx_slot.fx_id)) {
        return fail(command, (std::string(prefix) + ".fxId must be an fx_... identifier.").c_str());
      }
      if (command.fx_slot.index.has_value() &&
          (*command.fx_slot.index < 0 || *command.fx_slot.index > 512)) {
        return fail(command, (std::string(prefix) + ".index must be between 0 and 512.").c_str());
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::InsertFx: {
      const InsertFxParams& params = command.insert_fx;
      if (!valid_track_id(params.track_id)) {
        return fail(command, "insert_fx.trackId must be a track_... identifier.");
      }
      const int selectors =
          (params.name.empty() ? 0 : 1) + (params.plugin_id.empty() ? 0 : 1) + (params.ident.empty() ? 0 : 1);
      if (selectors == 0) {
        return fail(command, "insert_fx requires name, pluginId, or ident.");
      }
      if (!params.name.empty() && !valid_track_name(params.name)) {
        return fail(command, "insert_fx.name must be 1-256 characters without NUL.");
      }
      if (!params.plugin_id.empty() && !valid_plugin_id(params.plugin_id)) {
        return fail(command, "insert_fx.pluginId must be a plugin_... identifier.");
      }
      if (!params.ident.empty() &&
          (params.ident.size() > kMaxIdentBytes || contains_nul(params.ident))) {
        return fail(command, "insert_fx.ident must be 1-512 characters without NUL.");
      }
      if (params.index.has_value() && (*params.index < 0 || *params.index > 512)) {
        return fail(command, "insert_fx.index must be between 0 and 512.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::SetFxParameter: {
      const SetFxParameterParams& params = command.set_fx_parameter;
      if (!valid_track_id(params.track_id)) {
        return fail(command, "set_fx_parameter.trackId must be a track_... identifier.");
      }
      if (params.fx_id.empty() && !params.index.has_value()) {
        return fail(command, "set_fx_parameter requires fxId or index.");
      }
      if (!params.fx_id.empty() && !valid_fx_id(params.fx_id)) {
        return fail(command, "set_fx_parameter.fxId must be an fx_... identifier.");
      }
      if (params.index.has_value() && (*params.index < 0 || *params.index > 512)) {
        return fail(command, "set_fx_parameter.index must be between 0 and 512.");
      }
      if (!params.param_index.has_value() && params.param_name.empty()) {
        return fail(command, "set_fx_parameter requires paramIndex or paramName.");
      }
      if (params.param_index.has_value() &&
          (*params.param_index < 0 || *params.param_index > 4095)) {
        return fail(command, "set_fx_parameter.paramIndex must be between 0 and 4095.");
      }
      if (!params.param_name.empty() && !valid_track_name(params.param_name)) {
        return fail(command, "set_fx_parameter.paramName must be 1-256 characters without NUL.");
      }
      if (!params.value.has_value() || !std::isfinite(*params.value) ||
          *params.value < -1.0e9 || *params.value > 1.0e9) {
        return fail(command, "set_fx_parameter.value must be a finite number between -1e9 and 1e9.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::ApplySound: {
      const ApplySoundParams& params = command.apply_sound;
      if (!sound_intent_from_name(params.intent)) {
        return fail(command,
                    "apply_sound.intent must be make_dreamier, move_backward, increase_reverb, "
                    "increase_distortion, create_telephone_effect, or copy_fx_chain.");
      }
      if (!params.track_id.empty() && !valid_track_id(params.track_id)) {
        return fail(command, "apply_sound.trackId must be a track_... identifier.");
      }
      if (!params.source_track_id.empty() && !valid_track_id(params.source_track_id)) {
        return fail(command, "apply_sound.sourceTrackId must be a track_... identifier.");
      }
      if (!params.target.empty() && !valid_track_name(params.target)) {
        return fail(command, "apply_sound.target must be 1-256 characters without NUL.");
      }
      if (!params.source.empty() && !valid_track_name(params.source)) {
        return fail(command, "apply_sound.source must be 1-256 characters without NUL.");
      }
      if (!params.plugin.empty() && !valid_track_name(params.plugin)) {
        return fail(command, "apply_sound.plugin must be 1-256 characters without NUL.");
      }
      SoundSpec spec;
      spec.intent = *sound_intent_from_name(params.intent);
      spec.track_id = params.track_id;
      spec.target = params.target;
      spec.source_track_id = params.source_track_id;
      spec.source = params.source;
      spec.amount = params.amount.value_or(kDefaultSoundAmount);
      spec.plugin = params.plugin;
      const std::string error = validate_sound_spec(spec);
      if (!error.empty()) {
        return fail(command, error.c_str());
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::GetAutomation: {
      const GetAutomationParams& params = command.get_automation;
      if (!valid_track_id(params.track_id)) {
        return fail(command, "get_automation.trackId must be a track_... identifier.");
      }
      if (!params.fx_id.empty() && !valid_fx_id(params.fx_id)) {
        return fail(command, "get_automation.fxId must be an fx_... identifier.");
      }
      if (params.index.has_value() && (*params.index < 0 || *params.index > 512)) {
        return fail(command, "get_automation.index must be between 0 and 512.");
      }
      if (params.param_index.has_value() && (*params.param_index < 0 || *params.param_index > 4095)) {
        return fail(command, "get_automation.paramIndex must be between 0 and 4095.");
      }
      if (!params.param_name.empty() && !valid_track_name(params.param_name)) {
        return fail(command, "get_automation.paramName must be 1-256 characters without NUL.");
      }
      if ((params.param_index.has_value() || !params.param_name.empty()) && params.fx_id.empty() &&
          !params.index.has_value()) {
        return fail(command, "get_automation requires fxId or index when selecting a parameter.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::AddAutomationPoint: {
      const AddAutomationPointParams& params = command.add_automation_point;
      if (!valid_track_id(params.track_id)) {
        return fail(command, "add_automation_point.trackId must be a track_... identifier.");
      }
      if (params.fx_id.empty() && !params.index.has_value()) {
        return fail(command, "add_automation_point requires fxId or index.");
      }
      if (!params.fx_id.empty() && !valid_fx_id(params.fx_id)) {
        return fail(command, "add_automation_point.fxId must be an fx_... identifier.");
      }
      if (params.index.has_value() && (*params.index < 0 || *params.index > 512)) {
        return fail(command, "add_automation_point.index must be between 0 and 512.");
      }
      if (!params.param_index.has_value() && params.param_name.empty()) {
        return fail(command, "add_automation_point requires paramIndex or paramName.");
      }
      if (params.param_index.has_value() && (*params.param_index < 0 || *params.param_index > 4095)) {
        return fail(command, "add_automation_point.paramIndex must be between 0 and 4095.");
      }
      if (!params.param_name.empty() && !valid_track_name(params.param_name)) {
        return fail(command, "add_automation_point.paramName must be 1-256 characters without NUL.");
      }
      if (const char* error = validate_time_spec(params.time, true, false)) {
        return fail(command, error);
      }
      if (!params.value.has_value() || !std::isfinite(*params.value) || *params.value < 0.0 ||
          *params.value > 1.0) {
        return fail(command, "add_automation_point.value must be between 0.0 and 1.0.");
      }
      if (!params.shape.empty() && !envelope_shape_from_name(params.shape)) {
        return fail(command,
                    "add_automation_point.shape must be linear, square, slow, fast_start, fast_end, or bezier.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::ApplyEffectAutomation: {
      const ApplyEffectAutomationParams& params = command.apply_effect_automation;
      if (!automation_intent_from_name(params.intent)) {
        return fail(command,
                    "apply_effect_automation.intent must be increase_reverb, rise_feedback, or only_in_section.");
      }
      if (!params.track_id.empty() && !valid_track_id(params.track_id)) {
        return fail(command, "apply_effect_automation.trackId must be a track_... identifier.");
      }
      if (!params.target.empty() && !valid_track_name(params.target)) {
        return fail(command, "apply_effect_automation.target must be 1-256 characters without NUL.");
      }
      if (params.track_id.empty() && params.target.empty()) {
        return fail(command, "apply_effect_automation requires trackId or target.");
      }
      if (!params.section_id.empty() && !valid_section_id(params.section_id)) {
        return fail(command, "apply_effect_automation.sectionId must be a section_... identifier.");
      }
      if (!params.section_type.empty() && !normalize_section_type(params.section_type)) {
        return fail(command,
                    "apply_effect_automation.sectionType must be intro, verse, pre_chorus, chorus, bridge, "
                    "outro, or custom.");
      }
      if (params.occurrence.has_value() &&
          (*params.occurrence != -1 && (*params.occurrence < 1 || *params.occurrence > 32))) {
        return fail(command, "apply_effect_automation.occurrence must be -1 (last) or 1-32.");
      }
      const bool has_start = has_musical_start(params.time) || has_seconds_start(params.time);
      const bool has_length = length_field_count(params.time) > 0;
      if (has_start || has_length) {
        if (const char* error = validate_time_spec(params.time, true, true)) {
          return fail(command, error);
        }
      }
      if (params.amount.has_value() &&
          (!std::isfinite(*params.amount) || *params.amount < 0.01 || *params.amount > 1.0)) {
        return fail(command, "apply_effect_automation.amount must be between 0.01 and 1.0.");
      }
      if (params.bars.has_value() &&
          (!std::isfinite(*params.bars) || *params.bars < 0.25 || *params.bars > 32.0)) {
        return fail(command, "apply_effect_automation.bars must be between 0.25 and 32.0.");
      }
      if (!params.plugin.empty() && !valid_track_name(params.plugin)) {
        return fail(command, "apply_effect_automation.plugin must be 1-256 characters without NUL.");
      }
      if (!params.fx_id.empty() && !valid_fx_id(params.fx_id)) {
        return fail(command, "apply_effect_automation.fxId must be an fx_... identifier.");
      }
      if (!params.policy.empty() && params.policy != "replace" && params.policy != "overlay") {
        return fail(command, "apply_effect_automation.policy must be replace or overlay.");
      }
      const auto intent = automation_intent_from_name(params.intent);
      const bool has_section = !params.section_id.empty() || !params.section_type.empty();
      const bool has_range = has_start && has_length;
      const bool last_bars = intent && *intent == AutomationIntent::RiseFeedback && params.bars.has_value();
      if (!has_section && !has_range && !last_bars) {
        return fail(command,
                    "apply_effect_automation requires a section, a time range, or bars for rise_feedback.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::GetProjectSnapshot: {
      const GetProjectSnapshotParams& params = command.get_project_snapshot;
      if (params.plugin_limit.has_value() && (*params.plugin_limit < 1 || *params.plugin_limit > 4096)) {
        return fail(command, "get_project_snapshot.pluginLimit must be between 1 and 4096.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::GetSectionContext: {
      const GetSectionContextParams& params = command.get_section_context;
      if (!params.section_id.empty() && !valid_section_id(params.section_id)) {
        return fail(command, "get_section_context.sectionId must be a section_... identifier.");
      }
      if (!params.section_type.empty() && !normalize_section_type(params.section_type)) {
        return fail(command, "get_section_context.sectionType is not a known section type.");
      }
      if (params.section_id.empty() && params.section_type.empty()) {
        return fail(command, "get_section_context requires sectionId or sectionType.");
      }
      if (params.occurrence.has_value() &&
          (*params.occurrence != -1 && (*params.occurrence < 1 || *params.occurrence > 32))) {
        return fail(command, "get_section_context.occurrence must be -1 (last) or 1-32.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::RunReaScript: {
      const RunReaScriptParams& params = command.run_reascript;
      const std::string& script = params.script.empty() ? std::string("write_midi.lua") : params.script;
      if (script != "write_midi.lua") {
        return fail(command, "run_reascript.script must be write_midi.lua (checkpoint allowlist).");
      }
      if (params.job_text.empty() || params.job_text.size() > kMaxJobTextBytes || contains_nul(params.job_text)) {
        return fail(command, "run_reascript.jobText must be 1-100000 characters without NUL.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::AnalyzeMix: {
      if (const char* error = validate_mix_target(command.analyze_mix.target, "analyze_mix")) {
        return fail(command, error);
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::CompareMix: {
      if (!command.compare_mix.has_a || !command.compare_mix.has_b) {
        return fail(command, "compare_mix requires a and b targets.");
      }
      if (const char* error = validate_mix_target(command.compare_mix.a, "compare_mix.a")) {
        return fail(command, error);
      }
      if (const char* error = validate_mix_target(command.compare_mix.b, "compare_mix.b")) {
        return fail(command, error);
      }
      if (!command.compare_mix.intent.empty() && command.compare_mix.intent != "bigger") {
        return fail(command, "compare_mix.intent must be bigger or omitted.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::ApplyMaster: {
      const ApplyMasterParams& params = command.apply_master;
      if (!master_intent_from_name(params.intent)) {
        return fail(command, "apply_master.intent must be streaming, dynamic, loud, or omitted.");
      }
      if (const char* error = validate_mix_target(params.target, "apply_master")) {
        return fail(command, error);
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::ValidateDspGraph: {
      if (!command.validate_dsp_graph.graph.is_object() || command.validate_dsp_graph.graph.empty()) {
        return fail(command, "validate_dsp_graph requires a graph object.");
      }
      const std::string dumped = command.validate_dsp_graph.graph.dump();
      if (dumped.size() > 65536) {
        return fail(command, "validate_dsp_graph.graph exceeds 64KiB.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::InsertGeneratedFx: {
      const InsertGeneratedFxParams& params = command.insert_generated_fx;
      if (!valid_track_id(params.track_id)) {
        return fail(command, "insert_generated_fx.trackId must be a track_... identifier.");
      }
      const bool has_graph = params.graph.is_object() && !params.graph.empty();
      if (!has_graph && params.intent.empty()) {
        return fail(command, "insert_generated_fx requires graph or intent.");
      }
      if (!params.intent.empty() && (params.intent.size() > 64 || contains_nul(params.intent))) {
        return fail(command, "insert_generated_fx.intent must be 1-64 characters without NUL.");
      }
      if (has_graph) {
        const std::string dumped = params.graph.dump();
        if (dumped.size() > 65536) {
          return fail(command, "insert_generated_fx.graph exceeds 64KiB.");
        }
      }
      if (params.index.has_value() && (*params.index < 0 || *params.index > 512)) {
        return fail(command, "insert_generated_fx.index must be between 0 and 512.");
      }
      if (!params.source_track_id.empty() && !valid_track_id(params.source_track_id)) {
        return fail(command, "insert_generated_fx.sourceTrackId must be a track_... identifier.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::SetEffectMacro: {
      const SetEffectMacroParams& params = command.set_effect_macro;
      if (!valid_track_id(params.track_id)) {
        return fail(command, "set_effect_macro.trackId must be a track_... identifier.");
      }
      if (params.macro.empty() || params.macro.size() > 32 || contains_nul(params.macro)) {
        return fail(command, "set_effect_macro.macro must be 1-32 characters without NUL.");
      }
      if (!params.fx_id.empty() && !valid_fx_id(params.fx_id)) {
        return fail(command, "set_effect_macro.fxId must be an fx_... identifier.");
      }
      if (params.index.has_value() && (*params.index < 0 || *params.index > 512)) {
        return fail(command, "set_effect_macro.index must be between 0 and 512.");
      }
      int setters = 0;
      if (params.value.has_value()) {
        ++setters;
      }
      if (params.delta.has_value()) {
        ++setters;
      }
      if (params.amount.has_value()) {
        ++setters;
      }
      if (setters > 1) {
        return fail(command, "set_effect_macro accepts only one of value, delta, or amount.");
      }
      auto finite_unit = [](std::optional<double> v) {
        return v.has_value() && std::isfinite(*v) && *v >= -1.0 && *v <= 1.0;
      };
      if (params.value.has_value() &&
          (!std::isfinite(*params.value) || *params.value < -1.0e9 || *params.value > 1.0e9)) {
        return fail(command, "set_effect_macro.value must be a finite number.");
      }
      if (params.delta.has_value() && !finite_unit(params.delta)) {
        return fail(command, "set_effect_macro.delta must be between -1 and 1.");
      }
      if (params.amount.has_value() &&
          (!std::isfinite(*params.amount) || *params.amount < 0.01 || *params.amount > 1.0)) {
        return fail(command, "set_effect_macro.amount must be between 0.01 and 1.0.");
      }
      return DecodeResult{true, command, {}};
    }
    case CommandType::GetPluginAllowlist:
      return DecodeResult{true, command, {}};
    case CommandType::InstallPlugin: {
      const InstallPluginParams& params = command.install_plugin;
      if (params.id.empty() && params.file_name.empty()) {
        return fail(command, "install_plugin requires id or fileName.");
      }
      if (!params.id.empty() && (params.id.size() > 64 || contains_nul(params.id))) {
        return fail(command, "install_plugin.id must be 1-64 characters without NUL.");
      }
      if (!params.file_name.empty() && (params.file_name.size() > 180 || contains_nul(params.file_name))) {
        return fail(command, "install_plugin.fileName must be 1-180 characters without NUL.");
      }
      if (!params.url.empty()) {
        return fail(command, "install_plugin.url is not accepted from Command IR. Pin https+sha256 on the Windows allowlist.");
      }
      if (!params.query.empty()) {
        return fail(command, "install_plugin.query/search is not supported. This OS does not search the web for VSTs.");
      }
      if (!params.source.empty()) {
        std::string source = params.source;
        for (char& c : source) {
          c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (source != "inbox" && source != "url" && source != "reapack") {
          return fail(command, "install_plugin.source must be inbox, url, or reapack.");
        }
      }
      return DecodeResult{true, command, {}};
    }
  }

  return DecodeResult{
      false, {}, make_error(command.request_id, kErrorUnknownCommand, "Unknown command type.")};
}

}  // namespace rpos
