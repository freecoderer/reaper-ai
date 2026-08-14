#include "executor/handlers.h"

#include "commands/refs.h"
#include "commands/section_type.h"
#include "commands/validator.h"
#include "music/progression.h"
#include "music/scale.h"
#include "production/accompaniment.h"
#include "production/arrangement.h"
#include "production/mixing.h"
#include "protocol/json_codec.h"
#include "protocol/messages.h"
#include "reaper/audio.h"
#include "reaper/fx.h"
#include "reaper/items.h"
#include "reaper/markers.h"
#include "reaper/midi.h"
#include "reaper/project.h"
#include "reaper/sections.h"
#include "reaper/sends.h"
#include "reaper/undo.h"
#include "state/analyze.h"
#include "state/inspector.h"
#include "timeline/convert.h"
#include "timeline/reaper_map.h"
#include "transactions/history.h"
#include "utility/uuid.h"
#include "utility/version.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

#ifndef UNDO_STATE_ALL
#define UNDO_STATE_ALL -1
#endif

namespace rpos {

namespace {

nlohmann::json track_result(const TrackInfo& track) {
  return {
      {"trackId", track.id},
      {"index", track.index},
      {"name", track.name},
      {"volume", track.volume},
      {"pan", track.pan},
      {"mute", track.mute},
      {"solo", track.solo},
  };
}

nlohmann::json item_result(const ItemInfo& item) {
  return {
      {"itemId", item.id},
      {"trackId", item.track_id},
      {"name", item.name},
      {"type", item.type},
      {"startSeconds", item.start_seconds},
      {"lengthSeconds", item.length_seconds},
  };
}

nlohmann::json marker_result(const MarkerInfo& marker) {
  return {
      {"markerId", marker.id},
      {"index", marker.index},
      {"name", marker.name},
      {"positionSeconds", marker.position_seconds},
  };
}

nlohmann::json region_result(const RegionInfo& region) {
  return {
      {"regionId", region.id},
      {"index", region.index},
      {"name", region.name},
      {"startSeconds", region.start_seconds},
      {"endSeconds", region.end_seconds},
  };
}

nlohmann::json musical_json(const MusicalPosition& pos) {
  return {{"bar", pos.bar}, {"beat", pos.beat}, {"tick", pos.tick}};
}

nlohmann::json note_result(const MidiNoteInfo& note) {
  return {
      {"noteId", note.id},
      {"itemId", note.item_id},
      {"pitch", note.pitch},
      {"velocity", note.velocity},
      {"channel", note.channel},
      {"muted", note.muted},
      {"selected", note.selected},
      {"startSeconds", note.start_seconds},
      {"lengthSeconds", note.length_seconds},
      {"startQn", note.start_qn},
      {"lengthQn", note.length_qn},
      {"startPpq", note.start_ppq},
      {"endPpq", note.end_ppq},
      {"start", musical_json(note.start)},
      {"end", musical_json(note.end)},
  };
}

bool has_length(const TimeSpec& spec) {
  return spec.length_seconds.has_value() || spec.length_beats.has_value() || spec.length_qn.has_value() ||
         spec.length_bars.has_value();
}

Response item_missing_or_not_midi(const std::string& request_id, const std::string& item_id) {
  auto info = find_item_info(item_id);
  if (!info) {
    return make_error(request_id, kErrorItemNotFound, "Item does not exist.");
  }
  if (info->type != "midi") {
    return make_error(request_id, kErrorNotMidiItem, "Item is not a MIDI item.");
  }
  return {};
}

Response handle_ping(const Command& command) {
  return make_ok(command.request_id, {
      {"ok", true},
      {"extension", kExtensionName},
      {"version", kExtensionVersion},
  });
}

Response handle_create_track(const Command& command) {
  auto created = insert_named_track(command.create_track.name);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the track.");
  }
  return make_ok(command.request_id, track_result(*created));
}

Response handle_get_project_state(const Command& command) {
  return make_ok(command.request_id, inspect_project_state());
}

Response handle_undo(const Command& command) {
  const char* label = current_undo_label();
  if (!label) {
    return make_error(command.request_id, kErrorNothingToUndo, "Nothing to undo.");
  }
  const std::string label_copy = label;
  if (!perform_undo()) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER undo failed.");
  }
  mark_history_undone(label_copy);
  return make_ok(command.request_id, {
      {"undone", true},
      {"label", label_copy},
  });
}

Response handle_redo(const Command& command) {
  const char* label = current_redo_label();
  if (!label) {
    return make_error(command.request_id, kErrorNothingToRedo, "Nothing to redo.");
  }
  const std::string label_copy = label;
  if (!perform_redo()) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER redo failed.");
  }
  mark_history_redone(label_copy);
  return make_ok(command.request_id, {
      {"redone", true},
      {"label", label_copy},
  });
}

Response handle_rename_track(const Command& command) {
  auto renamed = rename_track(command.rename_track.track_id, command.rename_track.name);
  if (!renamed) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  return make_ok(command.request_id, track_result(*renamed));
}

Response handle_delete_track(const Command& command) {
  if (!find_track_info(command.delete_track.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  if (!delete_track(command.delete_track.track_id)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not delete the track.");
  }
  return make_ok(command.request_id, {
      {"deleted", true},
      {"trackId", command.delete_track.track_id},
  });
}

Response handle_set_track_volume(const Command& command) {
  if (!find_track_info(command.set_track_volume.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  auto updated = set_track_volume(command.set_track_volume.track_id, *command.set_track_volume.volume);
  if (!updated) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not set track volume.");
  }
  return make_ok(command.request_id, track_result(*updated));
}

Response handle_set_track_pan(const Command& command) {
  if (!find_track_info(command.set_track_pan.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  auto updated = set_track_pan(command.set_track_pan.track_id, *command.set_track_pan.pan);
  if (!updated) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not set track pan.");
  }
  return make_ok(command.request_id, track_result(*updated));
}

Response handle_set_tempo(const Command& command) {
  auto tempo = set_project_tempo(*command.set_tempo.bpm);
  if (!tempo) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not set project tempo.");
  }
  return make_ok(command.request_id, {{"tempo", *tempo}});
}

Response handle_analyze_source(const Command& command) {
  SourceResolveError error;
  auto item = resolve_analysis_source(command.analyze_source.item_id, command.analyze_source.track_id, &error);
  if (!item) {
    return make_error(command.request_id, error.code.empty() ? kErrorNoSource : error.code,
                      error.message.empty() ? "No source to analyze." : error.message);
  }
  nlohmann::json result = analyze_item_json(*item, &error);
  if (!error.code.empty()) {
    return make_error(command.request_id, error.code, error.message);
  }
  return make_ok(command.request_id, std::move(result));
}

Response handle_select_item(const Command& command) {
  if (!find_item_info(command.select_item.item_id)) {
    return make_error(command.request_id, kErrorItemNotFound, "Item does not exist.");
  }
  if (!select_only_item(command.select_item.item_id)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not select the item.");
  }
  return make_ok(command.request_id, {
      {"itemId", command.select_item.item_id},
      {"selected", true},
  });
}

Response handle_create_audio_item(const Command& command) {
  const CreateAudioItemParams& params = command.create_audio_item;
  if (!find_track_info(params.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  {
    std::ifstream in(params.path, std::ios::binary);
    if (!in) {
      return make_error(command.request_id, kErrorFileNotFound, "Audio file does not exist.");
    }
  }
  const double start = params.start_seconds.value_or(0.0);
  auto created = create_audio_item(params.track_id, params.path, start);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the audio item.");
  }
  return make_ok(command.request_id, item_result(*created));
}

Response handle_play(const Command& command) {
  transport_play();
  const TransportInfo transport = inspect_transport();
  return make_ok(command.request_id, {
      {"playing", transport.playing},
      {"paused", transport.paused},
      {"recording", transport.recording},
  });
}

Response handle_stop(const Command& command) {
  transport_stop();
  const TransportInfo transport = inspect_transport();
  return make_ok(command.request_id, {
      {"playing", transport.playing},
      {"paused", transport.paused},
      {"recording", transport.recording},
  });
}

Response handle_create_marker(const Command& command) {
  auto created = create_marker(command.create_marker.name, *command.create_marker.position_seconds);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the marker.");
  }
  return make_ok(command.request_id, marker_result(*created));
}

Response handle_delete_marker(const Command& command) {
  if (!find_marker(command.delete_marker.marker_id)) {
    return make_error(command.request_id, kErrorMarkerNotFound, "Marker does not exist.");
  }
  if (!delete_marker(command.delete_marker.marker_id)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not delete the marker.");
  }
  return make_ok(command.request_id, {
      {"deleted", true},
      {"markerId", command.delete_marker.marker_id},
  });
}

Response handle_create_region(const Command& command) {
  auto created = create_region(
      command.create_region.name,
      *command.create_region.start_seconds,
      *command.create_region.end_seconds);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the region.");
  }
  return make_ok(command.request_id, region_result(*created));
}

Response handle_delete_region(const Command& command) {
  if (!find_region(command.delete_region.region_id)) {
    return make_error(command.request_id, kErrorRegionNotFound, "Region does not exist.");
  }
  if (!delete_region(command.delete_region.region_id)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not delete the region.");
  }
  return make_ok(command.request_id, {
      {"deleted", true},
      {"regionId", command.delete_region.region_id},
  });
}

Response handle_create_midi_item(const Command& command) {
  if (!find_track_info(command.create_midi_item.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  auto resolved = resolve_time_range(command.create_midi_item.time);
  if (!resolved) {
    return make_error(command.request_id, kErrorReaperApi, "Could not resolve MIDI item time range.");
  }
  auto created = create_midi_item(
      command.create_midi_item.track_id, resolved->start_seconds, resolved->length_seconds);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the MIDI item.");
  }
  return make_ok(command.request_id, item_result(*created));
}

Response handle_insert_midi_note(const Command& command) {
  Response missing = item_missing_or_not_midi(command.request_id, command.insert_midi_note.item_id);
  if (!missing.request_id.empty() && !missing.success) {
    return missing;
  }
  auto resolved = resolve_time_range(command.insert_midi_note.time);
  if (!resolved) {
    return make_error(command.request_id, kErrorReaperApi, "Could not resolve MIDI note time range.");
  }
  auto created = insert_midi_note(
      command.insert_midi_note.item_id,
      *command.insert_midi_note.pitch,
      command.insert_midi_note.velocity.value_or(96),
      command.insert_midi_note.channel.value_or(0),
      resolved->start_seconds,
      resolved->length_seconds);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not insert the MIDI note.");
  }
  return make_ok(command.request_id, note_result(*created));
}

Response handle_get_midi_notes(const Command& command) {
  Response missing = item_missing_or_not_midi(command.request_id, command.get_midi_notes.item_id);
  if (!missing.request_id.empty() && !missing.success) {
    return missing;
  }
  nlohmann::json notes = nlohmann::json::array();
  for (const MidiNoteInfo& note : list_item_notes(command.get_midi_notes.item_id)) {
    notes.push_back(note_result(note));
  }
  return make_ok(command.request_id, {
      {"itemId", command.get_midi_notes.item_id},
      {"notes", std::move(notes)},
  });
}

Response handle_delete_midi_note(const Command& command) {
  Response missing = item_missing_or_not_midi(command.request_id, command.delete_midi_note.item_id);
  if (!missing.request_id.empty() && !missing.success) {
    return missing;
  }
  if (!find_item_note(command.delete_midi_note.item_id, command.delete_midi_note.note_id)) {
    return make_error(command.request_id, kErrorNoteNotFound, "MIDI note does not exist.");
  }
  if (!delete_midi_note(command.delete_midi_note.item_id, command.delete_midi_note.note_id)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not delete the MIDI note.");
  }
  return make_ok(command.request_id, {
      {"deleted", true},
      {"itemId", command.delete_midi_note.item_id},
      {"noteId", command.delete_midi_note.note_id},
  });
}

Response handle_move_midi_note(const Command& command) {
  Response missing = item_missing_or_not_midi(command.request_id, command.move_midi_note.item_id);
  if (!missing.request_id.empty() && !missing.success) {
    return missing;
  }
  auto current = find_item_note(command.move_midi_note.item_id, command.move_midi_note.note_id);
  if (!current) {
    return make_error(command.request_id, kErrorNoteNotFound, "MIDI note does not exist.");
  }
  TimeSpec spec = command.move_midi_note.time;
  if (!spec.start.bar.has_value() && !spec.start_seconds.has_value()) {
    spec.start_seconds = current->start_seconds;
  }
  if (!has_length(spec)) {
    spec.length_qn = current->length_qn;
  }
  auto resolved = resolve_time_range(spec);
  if (!resolved) {
    return make_error(command.request_id, kErrorReaperApi, "Could not resolve MIDI note time range.");
  }
  auto moved = move_midi_note(
      command.move_midi_note.item_id,
      command.move_midi_note.note_id,
      resolved->start_seconds,
      resolved->length_seconds);
  if (!moved) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not move the MIDI note.");
  }
  return make_ok(command.request_id, note_result(*moved));
}

Response handle_set_midi_velocity(const Command& command) {
  Response missing = item_missing_or_not_midi(command.request_id, command.set_midi_velocity.item_id);
  if (!missing.request_id.empty() && !missing.success) {
    return missing;
  }
  if (!find_item_note(command.set_midi_velocity.item_id, command.set_midi_velocity.note_id)) {
    return make_error(command.request_id, kErrorNoteNotFound, "MIDI note does not exist.");
  }
  auto updated = set_midi_velocity(
      command.set_midi_velocity.item_id,
      command.set_midi_velocity.note_id,
      *command.set_midi_velocity.velocity);
  if (!updated) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not set MIDI velocity.");
  }
  return make_ok(command.request_id, note_result(*updated));
}

std::string transaction_undo_label(const std::string& instruction) {
  std::string label = "AI: " + instruction;
  if (label.size() > 120) {
    label.resize(120);
  }
  return label;
}

void collect_affected_ids(const nlohmann::json& result, std::vector<std::string>& ids) {
  static const char* keys[] = {
      "trackId", "itemId", "sectionId", "copiedSectionId", "layerTrackId", "markerId", "regionId", "noteId"};
  for (const char* key : keys) {
    if (result.contains(key) && result[key].is_string()) {
      ids.push_back(result[key].get<std::string>());
    }
  }
}

Response handle_create_section(const Command& command) {
  auto resolved = resolve_time_range(command.create_section.time);
  if (!resolved) {
    return make_error(command.request_id, kErrorReaperApi, "Could not resolve section time range.");
  }
  auto created = create_section(
      command.create_section.name,
      command.create_section.section_type,
      resolved->start_seconds,
      resolved->start_seconds + resolved->length_seconds);
  if (!created) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not create the section.");
  }
  return make_ok(command.request_id, section_result_json(*created));
}

Response handle_delete_section(const Command& command) {
  if (!delete_section(command.delete_section.section_id)) {
    return make_error(command.request_id, kErrorSectionNotFound, "Section does not exist.");
  }
  return make_ok(command.request_id, {
      {"deleted", true},
      {"sectionId", command.delete_section.section_id},
  });
}

Response handle_get_history(const Command& command) {
  return make_ok(command.request_id, history_json());
}

Response handle_execute_transaction(const Command& command) {
  const ExecuteTransactionParams& params = command.execute_transaction;
  const std::string label = transaction_undo_label(params.instruction);
  std::vector<nlohmann::json> command_results;
  std::vector<std::string> command_types;
  std::vector<std::string> affected_ids;
  Response failure;
  bool failed = false;
  std::size_t failed_index = 0;

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    for (std::size_t i = 0; i < params.commands.size(); ++i) {
      nlohmann::json nested = params.commands[i];
      if (nested.contains("parameters")) {
        std::string ref_error;
        if (!apply_result_refs(nested["parameters"], command_results, &ref_error)) {
          failed = true;
          failed_index = i;
          failure = make_error(command.request_id, kErrorValidation, ref_error);
          break;
        }
      }
      DecodeResult decoded = parse_command_object(command.request_id, nested);
      if (!decoded.ok) {
        failed = true;
        failed_index = i;
        failure = decoded.error;
        break;
      }
      if (command_forbidden_in_transaction(decoded.command.type)) {
        failed = true;
        failed_index = i;
        failure = make_error(
            command.request_id,
            kErrorValidation,
            std::string(command_type_name(decoded.command.type)) + " cannot run inside execute_transaction.");
        break;
      }
      DecodeResult validated = validate_command(decoded.command);
      if (!validated.ok) {
        failed = true;
        failed_index = i;
        failure = validated.error;
        break;
      }
      Response nested_response = execute_command(validated.command);
      if (!nested_response.success) {
        failed = true;
        failed_index = i;
        failure = nested_response;
        break;
      }
      command_results.push_back(nested_response.result);
      command_types.push_back(command_type_name(validated.command.type));
      collect_affected_ids(nested_response.result, affected_ids);
    }
  }

  if (failed) {
    const char* undo_now = current_undo_label();
    if (undo_now && label == undo_now) {
      perform_undo();
    }
    std::string message = failure.error ? failure.error->message : "transaction command failed.";
    message = "commands[" + std::to_string(failed_index) + "]: " + message;
    const std::string code = failure.error ? failure.error->code : kErrorInternal;
    return make_error(command.request_id, code, message);
  }

  TransactionRecord record;
  record.id = std::string("txn_") + make_uuid();
  record.instruction = params.instruction;
  record.undo_label = label;
  record.status = "committed";
  record.command_types = command_types;
  record.affected_ids = affected_ids;
  record_transaction(record);

  nlohmann::json results = nlohmann::json::array();
  for (std::size_t i = 0; i < command_results.size(); ++i) {
    results.push_back({
        {"type", command_types[i]},
        {"result", command_results[i]},
    });
  }
  return make_ok(command.request_id, {
      {"transactionId", record.id},
      {"instruction", params.instruction},
      {"undoLabel", label},
      {"results", std::move(results)},
      {"affectedIds", affected_ids},
  });
}

ProgressionSpec progression_spec_from_params(const CreateChordProgressionParams& params) {
  ProgressionSpec spec;
  spec.key = params.key;
  spec.mode = params.mode.empty() ? "major" : params.mode;
  spec.symbols = params.progression;
  spec.bars = params.bars.value_or(8.0);
  spec.octave = params.octave.value_or(4);
  spec.voicing = params.voicing.empty() ? "close" : params.voicing;
  spec.inversion = params.inversion.value_or(0);
  spec.voice_leading = params.voice_leading.value_or(true);
  spec.include_bass = params.include_bass.value_or(false);
  spec.velocity = params.velocity.value_or(96);
  spec.channel = params.channel.value_or(0);
  return spec;
}

Response handle_create_chord_progression(const Command& command) {
  const CreateChordProgressionParams& params = command.create_chord_progression;
  TimeSpec time = params.time;
  if (!time.start.bar.has_value() && !time.start_seconds.has_value()) {
    time.start.bar = 1;
    time.start.beat = 1;
    time.start.tick = 0;
  }
  time.length_bars = params.bars;
  auto resolved = resolve_time_range(time);
  if (!resolved) {
    return make_error(command.request_id, kErrorReaperApi, "Could not resolve chord progression time range.");
  }

  ProgressionSpec spec = progression_spec_from_params(params);
  spec.total_qn = resolved->length_qn;
  spec.time_signature = project_time_signature_at(resolved->start_seconds);

  ProgressionResult generated;
  if (!compile_chord_progression(spec, &generated)) {
    const std::string message =
        generated.error.empty() ? "Could not compile chord progression." : generated.error;
    return make_error(command.request_id, kErrorValidation, message);
  }

  const bool top_level = !undo_group_active();
  const std::string label = "AI: Create chord progression";
  std::optional<TrackInfo> track;
  std::optional<ItemInfo> item;
  std::vector<MidiNoteInfo> inserted;
  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    if (!params.track_id.empty()) {
      track = find_track_info(params.track_id);
      if (!track) {
        failed = true;
        fail_code = kErrorTrackNotFound;
        fail_message = "Track does not exist.";
      }
    } else {
      const std::string name = params.track_name.empty() ? "AI Chords" : params.track_name;
      track = insert_named_track(name);
      if (!track) {
        failed = true;
        fail_message = "REAPER did not create the track.";
      }
    }
    if (!failed) {
      item = create_midi_item(track->id, resolved->start_seconds, resolved->length_seconds);
      if (!item) {
        failed = true;
        fail_message = "REAPER did not create the MIDI item.";
      }
    }
    if (!failed) {
      for (const Note& note : generated.notes) {
        const double start_qn = resolved->start_qn + note.start_qn;
        const double start_seconds = project_qn_to_seconds(start_qn);
        const double end_seconds = project_qn_to_seconds(start_qn + note.length_qn);
        auto created = insert_midi_note(
            item->id,
            note.pitch,
            note.velocity,
            note.channel,
            start_seconds,
            end_seconds - start_seconds);
        if (!created) {
          failed = true;
          fail_message = "REAPER did not insert a MIDI note.";
          break;
        }
        inserted.push_back(*created);
      }
    }
  }

  if (failed) {
    if (top_level) {
      const char* undo_now = current_undo_label();
      if (undo_now && label == undo_now) {
        perform_undo();
      }
    }
    return make_error(command.request_id, fail_code, fail_message);
  }

  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = "Create chord progression";
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"create_chord_progression"};
    record.affected_ids = {track->id, item->id};
    for (const MidiNoteInfo& note : inserted) {
      record.affected_ids.push_back(note.id);
    }
    record_transaction(record);
  }

  const TimeSignature ts = project_time_signature_at(resolved->start_seconds);
  const double bar_qn = qn_per_bar(ts);
  nlohmann::json chords = nlohmann::json::array();
  for (const ProgressionChord& chord : generated.chords) {
    const double start_seconds = project_qn_to_seconds(resolved->start_qn + chord.start_qn);
    const MusicalPosition start = project_seconds_to_musical(start_seconds);
    nlohmann::json pitches = nlohmann::json::array();
    for (int pitch : chord.pitches) {
      pitches.push_back(pitch);
    }
    if (chord.bass_pitch >= 0) {
      pitches.push_back(chord.bass_pitch);
    }
    chords.push_back({
        {"symbol", chord.symbol},
        {"root", chord.root},
        {"quality", chord.quality},
        {"startBar", start.bar},
        {"lengthBars", bar_qn > 0.0 ? chord.length_qn / bar_qn : 0.0},
        {"startQn", resolved->start_qn + chord.start_qn},
        {"lengthQn", chord.length_qn},
        {"pitches", std::move(pitches)},
    });
  }

  nlohmann::json notes = nlohmann::json::array();
  for (const MidiNoteInfo& note : inserted) {
    notes.push_back(note_result(note));
  }

  nlohmann::json symbols = nlohmann::json::array();
  for (const std::string& symbol : params.progression) {
    symbols.push_back(symbol);
  }

  return make_ok(command.request_id, {
      {"trackId", track->id},
      {"itemId", item->id},
      {"key", generated.key.root_name},
      {"mode", mode_name(generated.key.mode)},
      {"bars", spec.bars},
      {"voicing", spec.voicing},
      {"progression", std::move(symbols)},
      {"chords", std::move(chords)},
      {"notes", std::move(notes)},
      {"phrase",
       {{"start", musical_json(resolved->start)},
        {"lengthBars", spec.bars},
        {"motif", generated.phrase.motif},
        {"energy", generated.phrase.energy}}},
      {"section",
       {{"type", generated.section.type},
        {"start", musical_json(resolved->start)},
        {"lengthBars", spec.bars},
        {"harmony", generated.section.harmony},
        {"instrumentation", generated.section.instrumentation}}},
  });
}

Response handle_create_accompaniment(const Command& command) {
  const CreateAccompanimentParams& params = command.create_accompaniment;
  SourceResolveError error;
  auto item = resolve_analysis_source(params.item_id, params.track_id, &error);
  if (!item) {
    return make_error(command.request_id, error.code.empty() ? kErrorNoSource : error.code,
                      error.message.empty() ? "No source to accompany." : error.message);
  }

  auto analysis = analyze_item(*item, &error);
  if (!analysis) {
    return make_error(command.request_id, error.code.empty() ? kErrorEmptyItem : error.code,
                      error.message.empty() ? "Could not analyze source." : error.message);
  }

  AccompanimentSpec spec;
  spec.roles = params.roles;
  spec.density = params.density.value_or(kDefaultAccompanimentDensity);
  spec.track_name = params.track_name;

  AccompanimentResult generated;
  if (!compile_accompaniment(*analysis, spec, &generated)) {
    const std::string message =
        generated.error.empty() ? "Could not compile accompaniment." : generated.error;
    return make_error(command.request_id, kErrorValidation, message);
  }

  const bool top_level = !undo_group_active();
  const std::string label = "AI: Create accompaniment";
  std::vector<std::string> affected_ids;
  nlohmann::json parts = nlohmann::json::array();
  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    for (const AccompanimentPart& part : generated.parts) {
      auto track = insert_named_track(part.track_name);
      if (!track) {
        failed = true;
        fail_message = "REAPER did not create the accompaniment track.";
        break;
      }
      auto midi_item = create_midi_item(track->id, item->start_seconds, item->length_seconds);
      if (!midi_item) {
        failed = true;
        fail_message = "REAPER did not create the accompaniment MIDI item.";
        break;
      }
      const double item_start_qn = project_seconds_to_qn(item->start_seconds);
      std::vector<MidiNoteInfo> inserted;
      for (const Note& note : part.notes) {
        const double start_qn = item_start_qn + note.start_qn;
        const double start_seconds = project_qn_to_seconds(start_qn);
        const double end_seconds = project_qn_to_seconds(start_qn + note.length_qn);
        auto created = insert_midi_note(
            midi_item->id,
            note.pitch,
            note.velocity,
            note.channel,
            start_seconds,
            end_seconds - start_seconds);
        if (!created) {
          failed = true;
          fail_message = "REAPER did not insert an accompaniment MIDI note.";
          break;
        }
        inserted.push_back(*created);
      }
      if (failed) {
        break;
      }
      affected_ids.push_back(track->id);
      affected_ids.push_back(midi_item->id);
      nlohmann::json notes = nlohmann::json::array();
      for (const MidiNoteInfo& note : inserted) {
        affected_ids.push_back(note.id);
        notes.push_back(note_result(note));
      }
      parts.push_back({
          {"role", part.role},
          {"trackId", track->id},
          {"itemId", midi_item->id},
          {"trackName", track->name},
          {"noteCount", static_cast<int>(inserted.size())},
          {"notes", std::move(notes)},
      });
    }
  }

  if (failed) {
    if (top_level) {
      const char* undo_now = current_undo_label();
      if (undo_now && label == undo_now) {
        perform_undo();
      }
    }
    return make_error(command.request_id, fail_code, fail_message);
  }

  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = "Create accompaniment";
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"create_accompaniment"};
    record.affected_ids = affected_ids;
    record_transaction(record);
  }

  nlohmann::json roles = nlohmann::json::array();
  for (const std::string& role : params.roles) {
    roles.push_back(normalize_accompaniment_role(role));
  }

  nlohmann::json result = {
      {"sourceItemId", item->id},
      {"sourceTrackId", item->track_id},
      {"sourceKind", analysis->source_kind},
      {"roles", std::move(roles)},
      {"density", spec.density},
      {"startSeconds", item->start_seconds},
      {"lengthSeconds", item->length_seconds},
      {"groove",
       {{"noteCount", analysis->groove.note_count},
        {"onsetCount", analysis->groove.onset_count},
        {"meanIoiSeconds", analysis->groove.mean_ioi_seconds},
        {"ioiStdSeconds", analysis->groove.ioi_std_seconds},
        {"densityPerBar", analysis->groove.density_per_bar}}},
      {"harmony", analysis_harmony_json(analysis->harmony)},
      {"phrase",
       {{"start", musical_json(project_seconds_to_musical(item->start_seconds))},
        {"lengthBars", generated.phrase.length_bars},
        {"motif", generated.phrase.motif},
        {"energy", generated.phrase.energy}}},
      {"section",
       {{"type", generated.section.type},
        {"start", musical_json(project_seconds_to_musical(item->start_seconds))},
        {"lengthBars", generated.phrase.length_bars},
        {"harmony", generated.section.harmony},
        {"instrumentation", generated.section.instrumentation}}},
  };
  if (!parts.empty()) {
    result["trackId"] = parts.front()["trackId"];
    result["itemId"] = parts.front()["itemId"];
  }
  result["parts"] = std::move(parts);
  return make_ok(command.request_id, std::move(result));
}

bool item_covers_range(const ItemInfo& item, double start_seconds, double end_seconds) {
  return item.start_seconds <= start_seconds + 1e-4 &&
         (item.start_seconds + item.length_seconds) >= end_seconds - 1e-4;
}

bool is_layer_track_name(const std::string& name) {
  return name == "AI Layer" || name.compare(0, 8, "AI Layer") == 0;
}

struct LiveSectionNote {
  ArrangementNote musical;
  std::string track_id;
  std::string item_id;
  std::string note_id;
};

std::optional<SectionInfo> resolve_transform_section(const TransformSectionParams& params) {
  if (!params.section_id.empty()) {
    return find_section(params.section_id);
  }
  auto type = normalize_section_type(params.section_type);
  if (!type) {
    return std::nullopt;
  }
  std::vector<SectionInfo> matched;
  for (const SectionInfo& section : list_sections()) {
    if (section.type == *type) {
      matched.push_back(section);
    }
  }
  std::sort(matched.begin(), matched.end(), [](const SectionInfo& a, const SectionInfo& b) {
    return a.start_seconds < b.start_seconds;
  });
  if (matched.empty()) {
    return std::nullopt;
  }
  const int occurrence = params.occurrence.value_or(-1);
  if (occurrence < 0) {
    return matched.back();
  }
  if (occurrence < 1 || occurrence > static_cast<int>(matched.size())) {
    return std::nullopt;
  }
  return matched[static_cast<std::size_t>(occurrence - 1)];
}

std::vector<LiveSectionNote> collect_live_notes(double start_seconds, double end_seconds) {
  const double start_qn = project_seconds_to_qn(start_seconds);
  constexpr double kEps = 1e-4;
  std::vector<LiveSectionNote> out;
  for (const TrackInfo& track : list_tracks()) {
    for (const ItemInfo& item : list_track_items(track.id)) {
      if (item.type != "midi") {
        continue;
      }
      for (const MidiNoteInfo& note : list_item_notes(item.id)) {
        if (note.muted) {
          continue;
        }
        if (note.start_seconds + kEps < start_seconds) {
          continue;
        }
        if (note.start_seconds >= end_seconds - kEps) {
          continue;
        }
        LiveSectionNote live;
        live.musical.pitch = note.pitch;
        live.musical.velocity = note.velocity;
        live.musical.channel = note.channel;
        live.musical.start_qn = note.start_qn - start_qn;
        live.musical.length_qn = note.length_qn;
        live.track_id = track.id;
        live.item_id = item.id;
        live.note_id = note.id;
        out.push_back(std::move(live));
      }
    }
  }
  return out;
}

std::string name_with_suffix(const std::string& name, const char* suffix) {
  std::string out = name + suffix;
  if (out.size() <= 256) {
    return out;
  }
  const std::size_t keep = 256 - std::strlen(suffix);
  return name.substr(0, keep) + suffix;
}

bool insert_arranged_note(
    const ArrangementNote& note,
    double window_start_qn,
    const std::vector<LiveSectionNote>& live,
    const std::string& fallback_track_id,
    double range_start_seconds,
    double range_length_seconds,
    std::vector<std::string>* affected,
    nlohmann::json* inserted_json) {
  const double start_qn = window_start_qn + note.start_qn;
  const double start_seconds = project_qn_to_seconds(start_qn);
  const double end_seconds = project_qn_to_seconds(start_qn + note.length_qn);
  const double length_seconds = std::max(0.001, end_seconds - start_seconds);

  std::optional<ItemInfo> item;
  if (note.source_index >= 0 && static_cast<std::size_t>(note.source_index) < live.size()) {
    item = find_item_info(live[static_cast<std::size_t>(note.source_index)].item_id);
  }
  if (!item || !item_covers_range(*item, start_seconds, end_seconds)) {
    std::string track_id = fallback_track_id;
    if (track_id.empty() && note.source_index >= 0 &&
        static_cast<std::size_t>(note.source_index) < live.size()) {
      track_id = live[static_cast<std::size_t>(note.source_index)].track_id;
    }
    if (track_id.empty() && !live.empty()) {
      track_id = live.front().track_id;
    }
    item.reset();
    if (!track_id.empty()) {
      for (const ItemInfo& candidate : list_track_items(track_id)) {
        if (candidate.type == "midi" && item_covers_range(candidate, start_seconds, end_seconds)) {
          item = candidate;
          break;
        }
      }
    }
    if (!item) {
      if (track_id.empty()) {
        return false;
      }
      item = create_midi_item(track_id, range_start_seconds, range_length_seconds);
      if (!item) {
        return false;
      }
      affected->push_back(item->id);
    }
  }

  auto created =
      insert_midi_note(item->id, note.pitch, note.velocity, note.channel, start_seconds, length_seconds);
  if (!created) {
    return false;
  }
  affected->push_back(created->id);
  if (inserted_json) {
    inserted_json->push_back(note_result(*created));
  }
  return true;
}

bool write_notes_on_new_track(
    const std::string& track_name,
    const std::vector<ArrangementNote>& notes,
    double start_seconds,
    double length_seconds,
    double window_start_qn,
    std::vector<std::string>* affected,
    std::optional<TrackInfo>* track_out,
    std::optional<ItemInfo>* item_out,
    nlohmann::json* notes_json) {
  auto track = insert_named_track(track_name);
  if (!track) {
    return false;
  }
  auto item = create_midi_item(track->id, start_seconds, length_seconds);
  if (!item) {
    return false;
  }
  affected->push_back(track->id);
  affected->push_back(item->id);
  for (const ArrangementNote& note : notes) {
    const double abs_qn = window_start_qn + note.start_qn;
    const double note_start = project_qn_to_seconds(abs_qn);
    const double note_end = project_qn_to_seconds(abs_qn + note.length_qn);
    auto created = insert_midi_note(
        item->id, note.pitch, note.velocity, note.channel, note_start, std::max(0.001, note_end - note_start));
    if (!created) {
      return false;
    }
    affected->push_back(created->id);
    if (notes_json) {
      notes_json->push_back(note_result(*created));
    }
  }
  if (track_out) {
    *track_out = track;
  }
  if (item_out) {
    *item_out = item;
  }
  return true;
}

int remove_layer_in_section(
    const TransformSectionParams& params, const SectionInfo& section, std::vector<std::string>* affected) {
  int removed = 0;
  const std::vector<TrackInfo> tracks = list_tracks();
  for (const TrackInfo& track : tracks) {
    if (!params.track_id.empty() && track.id != params.track_id) {
      continue;
    }
    if (params.track_id.empty() && !is_layer_track_name(track.name)) {
      continue;
    }
    const std::vector<ItemInfo> items = list_track_items(track.id);
    for (const ItemInfo& item : items) {
      const double item_end = item.start_seconds + item.length_seconds;
      const bool overlaps =
          item.start_seconds < section.end_seconds - 1e-4 && item_end > section.start_seconds + 1e-4;
      if (!overlaps) {
        continue;
      }
      const bool fully_inside =
          item.start_seconds >= section.start_seconds - 1e-4 && item_end <= section.end_seconds + 1e-4;
      if (fully_inside || item.type != "midi") {
        if (delete_item(item.id)) {
          affected->push_back(item.id);
          ++removed;
        }
        continue;
      }
      const std::vector<MidiNoteInfo> notes = list_item_notes(item.id);
      for (const MidiNoteInfo& note : notes) {
        if (note.start_seconds + 1e-4 < section.start_seconds ||
            note.start_seconds >= section.end_seconds - 1e-4) {
          continue;
        }
        if (delete_midi_note(item.id, note.id)) {
          affected->push_back(note.id);
          ++removed;
        }
      }
    }
    if (list_track_items(track.id).empty()) {
      if (delete_track(track.id)) {
        affected->push_back(track.id);
      }
    }
  }
  return removed;
}

Response handle_transform_section(const Command& command) {
  const TransformSectionParams& params = command.transform_section;
  auto transform = arrangement_transform_from_name(params.transform);
  if (!transform) {
    return make_error(command.request_id, kErrorValidation, "Unknown arrangement transform.");
  }
  auto section = resolve_transform_section(params);
  if (!section) {
    return make_error(command.request_id, kErrorSectionNotFound, "Section does not exist.");
  }

  const double start_qn = project_seconds_to_qn(section->start_seconds);
  const double end_qn = project_seconds_to_qn(section->end_seconds);
  const double length_qn = std::max(0.001, end_qn - start_qn);
  const double length_seconds = std::max(0.001, section->end_seconds - section->start_seconds);

  ArrangementSpec spec;
  spec.transform = *transform;
  spec.amount = params.amount.value_or(kDefaultArrangementAmount);
  spec.layer_role = params.layer_role.empty() ? "double" : normalize_layer_role(params.layer_role);
  spec.transition_bars = params.bars.value_or(kDefaultTransitionBars);
  spec.section_length_qn = length_qn;
  spec.time_signature = project_time_signature_at(section->start_seconds);

  std::vector<LiveSectionNote> live = collect_live_notes(section->start_seconds, section->end_seconds);
  std::vector<ArrangementNote> musical;
  musical.reserve(live.size());
  for (const LiveSectionNote& note : live) {
    musical.push_back(note.musical);
  }

  if (*transform != ArrangementTransform::AddTransition &&
      *transform != ArrangementTransform::RemoveLayer && live.empty()) {
    return make_error(command.request_id, kErrorEmptyItem, "Section has no MIDI notes in range.");
  }

  ArrangementDelta generated;
  if (!compile_arrangement(musical, spec, &generated)) {
    const std::string message = generated.error.empty() ? "Could not compile arrangement." : generated.error;
    return make_error(command.request_id, kErrorValidation, message);
  }

  if (*transform == ArrangementTransform::AddTransition &&
      start_qn + 1e-6 < generated.transition_length_qn) {
    return make_error(command.request_id, kErrorValidation, "No time before the section for a transition.");
  }

  const bool top_level = !undo_group_active();
  const std::string label = arrangement_undo_label(*transform);
  std::vector<std::string> affected_ids = {section->id};
  nlohmann::json inserted = nlohmann::json::array();
  int notes_updated = 0;
  int notes_deleted = 0;
  int notes_inserted = 0;
  std::optional<TrackInfo> extra_track;
  std::optional<ItemInfo> extra_item;
  std::optional<SectionInfo> copied_section;
  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);

    const bool mutate_existing = *transform == ArrangementTransform::IncreaseEnergy ||
                                 *transform == ArrangementTransform::DecreaseEnergy;

    if (mutate_existing) {
      for (const auto& update : generated.velocity_updates) {
        if (update.first >= live.size()) {
          continue;
        }
        const LiveSectionNote& src = live[update.first];
        auto changed = set_midi_velocity(src.item_id, src.note_id, update.second);
        if (!changed) {
          failed = true;
          fail_message = "REAPER did not update MIDI velocity.";
          break;
        }
        ++notes_updated;
        affected_ids.push_back(changed->id);
      }

      if (!failed) {
        std::vector<std::size_t> deletes = generated.delete_indices;
        std::sort(deletes.begin(), deletes.end());
        std::reverse(deletes.begin(), deletes.end());
        for (std::size_t index : deletes) {
          if (index >= live.size()) {
            continue;
          }
          const LiveSectionNote& src = live[index];
          if (!delete_midi_note(src.item_id, src.note_id)) {
            failed = true;
            fail_message = "REAPER did not delete a MIDI note.";
            break;
          }
          ++notes_deleted;
          affected_ids.push_back(src.note_id);
        }
      }

      if (!failed) {
        for (const ArrangementNote& note : generated.insert) {
          if (!insert_arranged_note(
                  note, start_qn, live, "", section->start_seconds, length_seconds, &affected_ids, &inserted)) {
            failed = true;
            fail_message = "REAPER did not insert an arrangement MIDI note.";
            break;
          }
          ++notes_inserted;
        }
      }
    }

    if (!failed && *transform == ArrangementTransform::AddLayer) {
      if (generated.layer.empty()) {
        failed = true;
        fail_code = kErrorEmptyItem;
        fail_message = "Section has no pitched notes to layer.";
      } else if (!write_notes_on_new_track(
                     "AI Layer", generated.layer, section->start_seconds, length_seconds, start_qn,
                     &affected_ids, &extra_track, &extra_item, &inserted)) {
        failed = true;
        fail_message = "REAPER did not create the section layer.";
      } else {
        notes_inserted += static_cast<int>(generated.layer.size());
      }
    }

    if (!failed && *transform == ArrangementTransform::RemoveLayer) {
      const int removed = remove_layer_in_section(params, *section, &affected_ids);
      notes_deleted += removed;
      if (removed == 0) {
        std::vector<std::size_t> deletes = generated.delete_indices;
        std::sort(deletes.begin(), deletes.end());
        std::reverse(deletes.begin(), deletes.end());
        for (std::size_t index : deletes) {
          if (index >= live.size()) {
            continue;
          }
          const LiveSectionNote& src = live[index];
          if (delete_midi_note(src.item_id, src.note_id)) {
            ++notes_deleted;
            affected_ids.push_back(src.note_id);
          }
        }
        if (notes_deleted == 0) {
          failed = true;
          fail_code = kErrorEmptyItem;
          fail_message = "No layer to remove in this section.";
        }
      }
    }

    if (!failed && *transform == ArrangementTransform::DuplicateWithVariation) {
      copied_section = create_section(
          name_with_suffix(section->name, " (copy)"), section->type, section->end_seconds,
          section->end_seconds + length_seconds);
      if (!copied_section) {
        failed = true;
        fail_message = "REAPER did not create the duplicated section.";
      } else {
        affected_ids.push_back(copied_section->id);
        std::map<std::string, std::vector<ArrangementNote>> by_track;
        for (const ArrangementNote& note : generated.duplicate) {
          std::string track_id;
          if (note.source_index >= 0 && static_cast<std::size_t>(note.source_index) < live.size()) {
            track_id = live[static_cast<std::size_t>(note.source_index)].track_id;
          } else if (!live.empty()) {
            track_id = live.front().track_id;
          }
          if (!track_id.empty()) {
            by_track[track_id].push_back(note);
          }
        }
        const double dest_start_qn = project_seconds_to_qn(section->end_seconds);
        for (const auto& entry : by_track) {
          auto item = create_midi_item(entry.first, section->end_seconds, length_seconds);
          if (!item) {
            failed = true;
            fail_message = "REAPER did not create a duplicated MIDI item.";
            break;
          }
          affected_ids.push_back(item->id);
          extra_item = item;
          for (const ArrangementNote& note : entry.second) {
            const double abs_qn = dest_start_qn + note.start_qn;
            const double note_start = project_qn_to_seconds(abs_qn);
            const double note_end = project_qn_to_seconds(abs_qn + note.length_qn);
            auto created = insert_midi_note(
                item->id, note.pitch, note.velocity, note.channel, note_start,
                std::max(0.001, note_end - note_start));
            if (!created) {
              failed = true;
              fail_message = "REAPER did not insert a duplicated MIDI note.";
              break;
            }
            ++notes_inserted;
            affected_ids.push_back(created->id);
            inserted.push_back(note_result(*created));
          }
          if (failed) {
            break;
          }
        }
      }
    }

    if (!failed && *transform == ArrangementTransform::AddTransition) {
      const double trans_start_qn = start_qn - generated.transition_length_qn;
      const double trans_start_seconds = project_qn_to_seconds(trans_start_qn);
      const double trans_length_seconds = std::max(0.001, section->start_seconds - trans_start_seconds);
      if (!write_notes_on_new_track(
              "AI Transition", generated.transition, trans_start_seconds, trans_length_seconds, trans_start_qn,
              &affected_ids, &extra_track, &extra_item, &inserted)) {
        failed = true;
        fail_message = "REAPER did not create the transition.";
      } else {
        notes_inserted += static_cast<int>(generated.transition.size());
      }
    }
  }

  if (failed) {
    if (top_level) {
      const char* undo_now = current_undo_label();
      if (undo_now && label == undo_now) {
        perform_undo();
      }
    }
    return make_error(command.request_id, fail_code, fail_message);
  }

  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = std::string("Transform section: ") + arrangement_transform_name(*transform);
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"transform_section"};
    record.affected_ids = affected_ids;
    record_transaction(record);
  }

  nlohmann::json result = {
      {"sectionId", section->id},
      {"transform", arrangement_transform_name(*transform)},
      {"name", section->name},
      {"type", section->type},
      {"startSeconds", section->start_seconds},
      {"endSeconds", section->end_seconds},
      {"amount", spec.amount},
      {"notesUpdated", notes_updated},
      {"notesInserted", notes_inserted},
      {"notesDeleted", notes_deleted},
      {"inserted", std::move(inserted)},
      {"affectedIds", affected_ids},
  };
  if (extra_track) {
    result["trackId"] = extra_track->id;
    result["layerTrackId"] = extra_track->id;
  }
  if (extra_item) {
    result["itemId"] = extra_item->id;
  }
  if (copied_section) {
    result["copiedSectionId"] = copied_section->id;
    result["sectionId"] = copied_section->id;
    result["sourceSectionId"] = section->id;
  }
  return make_ok(command.request_id, std::move(result));
}

std::vector<MixTrackState> snapshot_mix_tracks() {
  std::vector<MixTrackState> rows;
  for (const TrackInfo& track : list_tracks()) {
    MixTrackState row;
    row.id = track.id;
    row.name = track.name;
    row.volume = track.volume;
    row.pan = track.pan;
    for (const FxInfo& fx : list_track_fx_by_id(track.id)) {
      if (fx_name_matches(fx.name, "ReaEQ")) {
        row.has_eq = true;
      }
      if (fx_name_matches(fx.name, "ReaComp")) {
        row.has_comp = true;
      }
      if (fx_name_matches(fx.name, "ReaVerbate") || fx_name_matches(fx.name, "ReaVerb")) {
        row.has_reverb = true;
      }
    }
    rows.push_back(row);
  }
  return rows;
}

std::string resolve_mix_bus(const MixAction& action, std::map<std::string, std::string>* buses,
                            std::vector<std::string>* affected, bool* created_bus) {
  if (!action.dest_track_id.empty()) {
    if (find_track_by_id(action.dest_track_id)) {
      return action.dest_track_id;
    }
  }
  const std::string name = action.bus_name.empty() ? kDefaultReverbBusName : action.bus_name;
  auto found = buses->find(name);
  if (found != buses->end()) {
    return found->second;
  }
  for (const TrackInfo& track : list_tracks()) {
    if (ascii_lower(track.name) == ascii_lower(name)) {
      (*buses)[name] = track.id;
      return track.id;
    }
  }
  auto created = insert_named_track(name);
  if (!created) {
    return {};
  }
  (*buses)[name] = created->id;
  affected->push_back(created->id);
  if (created_bus) {
    *created_bus = true;
  }
  return created->id;
}

Response handle_apply_mix(const Command& command) {
  const ApplyMixParams& params = command.apply_mix;
  auto intent = mix_intent_from_name(params.intent);
  if (!intent) {
    return make_error(command.request_id, kErrorValidation, "Unknown mix intent.");
  }

  MixSpec spec;
  spec.intent = *intent;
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

  const std::vector<MixTrackState> snapshot = snapshot_mix_tracks();
  MixPlan plan;
  if (!compile_mix(spec, snapshot, &plan)) {
    const std::string message = plan.error.empty() ? "Could not compile mix." : plan.error;
    const char* code =
        message.find("not found") != std::string::npos ? kErrorTrackNotFound : kErrorValidation;
    return make_error(command.request_id, code, message);
  }

  const bool top_level = !undo_group_active();
  const std::string label = mix_undo_label(*intent);
  std::vector<std::string> affected_ids;
  if (!plan.primary_track_id.empty()) {
    affected_ids.push_back(plan.primary_track_id);
  }
  if (!plan.other_track_id.empty()) {
    affected_ids.push_back(plan.other_track_id);
  }

  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;
  std::string bus_track_id;
  std::map<std::string, std::string> buses;
  nlohmann::json actions_json = nlohmann::json::array();

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    for (const MixAction& action : plan.actions) {
      switch (action.kind) {
        case MixActionKind::SetVolume: {
          auto updated = set_track_volume(action.track_id, action.volume);
          if (!updated) {
            failed = true;
            fail_code = kErrorTrackNotFound;
            fail_message = "REAPER did not set track volume.";
          } else {
            affected_ids.push_back(updated->id);
            actions_json.push_back({{"kind", "set_volume"}, {"trackId", updated->id}, {"volume", updated->volume}});
          }
          break;
        }
        case MixActionKind::SetPan: {
          auto updated = set_track_pan(action.track_id, action.pan);
          if (!updated) {
            failed = true;
            fail_code = kErrorTrackNotFound;
            fail_message = "REAPER did not set track pan.";
          } else {
            affected_ids.push_back(updated->id);
            actions_json.push_back({{"kind", "set_pan"}, {"trackId", updated->id}, {"pan", updated->pan}});
          }
          break;
        }
        case MixActionKind::EnsureEq: {
          MediaTrack* track = find_track_by_id(action.track_id);
          const int fx = ensure_track_eq(track);
          if (fx < 0) {
            failed = true;
            fail_message = "REAPER did not insert ReaEQ.";
          } else {
            actions_json.push_back({{"kind", "ensure_eq"}, {"trackId", action.track_id}, {"fxIndex", fx}});
          }
          break;
        }
        case MixActionKind::SetEqBand: {
          MediaTrack* track = find_track_by_id(action.track_id);
          int fx = ensure_track_eq(track);
          const bool applied =
              fx >= 0 && set_track_eq_band(track, fx, action.eq.band_type, action.eq.band_index,
                                           action.eq.freq_hz, action.eq.gain_db, action.eq.q,
                                           action.eq.enabled);
          if (fx < 0) {
            failed = true;
            fail_message = "REAPER did not insert ReaEQ.";
          } else {
            actions_json.push_back({
                {"kind", "set_eq_band"},
                {"trackId", action.track_id},
                {"applied", applied},
                {"freqHz", action.eq.freq_hz},
                {"gainDb", action.eq.gain_db},
            });
          }
          break;
        }
        case MixActionKind::EnsureComp: {
          MediaTrack* track = find_track_by_id(action.track_id);
          const int fx = ensure_track_fx(track, action.fx_name.empty() ? "ReaComp" : action.fx_name);
          if (fx < 0) {
            failed = true;
            fail_message = "REAPER did not insert ReaComp.";
          } else {
            actions_json.push_back({{"kind", "ensure_comp"}, {"trackId", action.track_id}, {"fxIndex", fx}});
          }
          break;
        }
        case MixActionKind::SetFxParam: {
          MediaTrack* track = find_track_by_id(action.track_id);
          const int fx = find_track_fx_index(track, action.fx_name.empty() ? "ReaComp" : action.fx_name);
          if (fx < 0 || !set_track_fx_param_by_name(track, fx, action.param_name, action.param_value)) {
            // Stock parameter names vary; FX presence is the mix MVP guarantee.
            actions_json.push_back({
                {"kind", "set_fx_param"},
                {"trackId", action.track_id},
                {"applied", false},
                {"param", action.param_name},
            });
          } else {
            actions_json.push_back({
                {"kind", "set_fx_param"},
                {"trackId", action.track_id},
                {"applied", true},
                {"param", action.param_name},
            });
          }
          break;
        }
        case MixActionKind::EnsureBus: {
          bool created = false;
          const std::string bus_id = resolve_mix_bus(action, &buses, &affected_ids, &created);
          if (bus_id.empty()) {
            failed = true;
            fail_message = "REAPER did not create the mix bus.";
            break;
          }
          bus_track_id = bus_id;
          MediaTrack* bus = find_track_by_id(bus_id);
          const int fx = ensure_track_fx(bus, action.fx_name.empty() ? "ReaVerbate" : action.fx_name);
          if (fx < 0) {
            failed = true;
            fail_message = "REAPER did not insert ReaVerbate on the mix bus.";
          } else {
            actions_json.push_back({
                {"kind", "ensure_bus"},
                {"trackId", bus_id},
                {"created", created},
                {"fxIndex", fx},
            });
          }
          break;
        }
        case MixActionKind::EnsureSend: {
          std::string dest_id = action.dest_track_id;
          if (dest_id.empty()) {
            dest_id = resolve_mix_bus(action, &buses, &affected_ids, nullptr);
          }
          MediaTrack* src = find_track_by_id(action.track_id);
          MediaTrack* dest = find_track_by_id(dest_id);
          if (!src || !dest) {
            failed = true;
            fail_code = kErrorTrackNotFound;
            fail_message = "Send source or destination track was not found.";
            break;
          }
          const int send = ensure_track_send(src, dest, action.send_volume);
          if (send < 0) {
            failed = true;
            fail_message = "REAPER did not create the track send.";
          } else {
            bus_track_id = dest_id;
            affected_ids.push_back(dest_id);
            actions_json.push_back({
                {"kind", "ensure_send"},
                {"trackId", action.track_id},
                {"destTrackId", dest_id},
                {"sendIndex", send},
                {"volume", action.send_volume},
            });
          }
          break;
        }
      }
      if (failed) {
        break;
      }
    }
    if (!failed) {
      refresh_reaper_ui();
    }
  }

  if (failed) {
    if (top_level) {
      const char* undo_now = current_undo_label();
      if (undo_now && label == undo_now) {
        perform_undo();
      }
    }
    return make_error(command.request_id, fail_code, fail_message);
  }

  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = std::string("Mix: ") + mix_intent_name(*intent);
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"apply_mix"};
    record.affected_ids = affected_ids;
    record_transaction(record);
  }

  nlohmann::json result = {
      {"intent", mix_intent_name(*intent)},
      {"amount", spec.amount},
      {"actions", std::move(actions_json)},
      {"affectedIds", affected_ids},
  };
  if (!plan.primary_track_id.empty()) {
    result["trackId"] = plan.primary_track_id;
    if (auto info = find_track_info(plan.primary_track_id)) {
      result["volume"] = info->volume;
      result["pan"] = info->pan;
      result["name"] = info->name;
    }
  }
  if (!plan.other_track_id.empty()) {
    result["otherTrackId"] = plan.other_track_id;
  }
  if (!bus_track_id.empty()) {
    result["busTrackId"] = bus_track_id;
  }
  return make_ok(command.request_id, std::move(result));
}

}  // namespace


Response execute_command(const Command& command) {
  switch (command.type) {
    case CommandType::Ping:
      return handle_ping(command);
    case CommandType::CreateTrack:
      return handle_create_track(command);
    case CommandType::GetProjectState:
      return handle_get_project_state(command);
    case CommandType::Undo:
      return handle_undo(command);
    case CommandType::Redo:
      return handle_redo(command);
    case CommandType::RenameTrack:
      return handle_rename_track(command);
    case CommandType::DeleteTrack:
      return handle_delete_track(command);
    case CommandType::SetTrackVolume:
      return handle_set_track_volume(command);
    case CommandType::SetTrackPan:
      return handle_set_track_pan(command);
    case CommandType::Play:
      return handle_play(command);
    case CommandType::Stop:
      return handle_stop(command);
    case CommandType::CreateMarker:
      return handle_create_marker(command);
    case CommandType::DeleteMarker:
      return handle_delete_marker(command);
    case CommandType::CreateRegion:
      return handle_create_region(command);
    case CommandType::DeleteRegion:
      return handle_delete_region(command);
    case CommandType::CreateMidiItem:
      return handle_create_midi_item(command);
    case CommandType::InsertMidiNote:
      return handle_insert_midi_note(command);
    case CommandType::GetMidiNotes:
      return handle_get_midi_notes(command);
    case CommandType::DeleteMidiNote:
      return handle_delete_midi_note(command);
    case CommandType::MoveMidiNote:
      return handle_move_midi_note(command);
    case CommandType::SetMidiVelocity:
      return handle_set_midi_velocity(command);
    case CommandType::CreateSection:
      return handle_create_section(command);
    case CommandType::DeleteSection:
      return handle_delete_section(command);
    case CommandType::ExecuteTransaction:
      return handle_execute_transaction(command);
    case CommandType::GetHistory:
      return handle_get_history(command);
    case CommandType::CreateChordProgression:
      return handle_create_chord_progression(command);
    case CommandType::SetTempo:
      return handle_set_tempo(command);
    case CommandType::AnalyzeSource:
      return handle_analyze_source(command);
    case CommandType::SelectItem:
      return handle_select_item(command);
    case CommandType::CreateAudioItem:
      return handle_create_audio_item(command);
    case CommandType::CreateAccompaniment:
      return handle_create_accompaniment(command);
    case CommandType::TransformSection:
      return handle_transform_section(command);
    case CommandType::ApplyMix:
      return handle_apply_mix(command);
  }
  return make_error(command.request_id, kErrorUnknownCommand, "Unknown command type.");
}

}  // namespace rpos
