#include "executor/handlers.h"

#include "commands/refs.h"
#include "commands/section_type.h"
#include "commands/validator.h"
#include "music/progression.h"
#include "music/scale.h"
#include "plugins/capabilities.h"
#include "production/accompaniment.h"
#include "production/arrangement.h"
#include "production/midi_part.h"
#include "production/mixing.h"
#include "production/sound_design.h"
#include "production/automation.h"
#include "protocol/json_codec.h"
#include "protocol/messages.h"
#include "reaper/audio.h"
#include "reaper/automation.h"
#include "reaper/fx.h"
#include "reaper/items.h"
#include "reaper/markers.h"
#include "reaper/midi.h"
#include "reaper/project.h"
#include "reaper/sections.h"
#include "reaper/sends.h"
#include "reaper/undo.h"
#include "state/analyze.h"
#include "state/context.h"
#include "state/inspector.h"
#include "state/snapshot.h"
#include "timeline/convert.h"
#include "timeline/reaper_map.h"
#include "transactions/history.h"
#include "utility/uuid.h"
#include "utility/version.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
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

Response handle_get_project_snapshot(const Command& command) {
  const GetProjectSnapshotParams& params = command.get_project_snapshot;
  const int limit = params.plugin_limit.value_or(256);
  return make_ok(command.request_id, build_project_snapshot(params.attach_analysis, limit));
}

Response handle_get_selected_context(const Command& command) {
  nlohmann::json snapshot = build_project_snapshot(true, 48);
  return make_ok(command.request_id, selected_project_context(snapshot));
}

Response handle_get_section_context(const Command& command) {
  const GetSectionContextParams& params = command.get_section_context;
  nlohmann::json snapshot = build_project_snapshot(false, 48);
  const int occurrence = params.occurrence.value_or(-1);
  nlohmann::json context =
      section_project_context(snapshot, params.section_id, params.section_type, occurrence);
  if (context.contains("section") && context["section"].is_null()) {
    return make_error(command.request_id, kErrorSectionNotFound, "Section does not exist.");
  }
  return make_ok(command.request_id, std::move(context));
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

Response handle_run_reascript(const Command& command) {
  const RunReaScriptParams& params = command.run_reascript;
  const std::string script_name = params.script.empty() ? std::string("write_midi.lua") : params.script;
  if (!GetResourcePath || !AddRemoveReaScript || !Main_OnCommand) {
    return make_error(command.request_id, kErrorReaperApi,
                     "REAPER ReaScript APIs are unavailable (AddRemoveReaScript / Main_OnCommand).");
  }
  const char* resource = GetResourcePath();
  if (!resource || resource[0] == '\0') {
    return make_error(command.request_id, kErrorReaperApi, "GetResourcePath returned empty.");
  }
  const std::filesystem::path root(resource);
  const std::filesystem::path script_path = root / "Scripts" / "reaper_ai" / script_name;
  const std::filesystem::path job_dir = root / "reaper-ai";
  const std::filesystem::path job_path = job_dir / "melody_job.txt";
  const std::filesystem::path result_path = job_dir / "melody_result.txt";
  std::error_code ec;
  std::filesystem::create_directories(job_dir, ec);
  if (!std::filesystem::exists(script_path)) {
    return make_error(command.request_id, kErrorReaperApi,
                     "ReaScript not installed: " + script_path.string() +
                         ". Copy reascripts/reaper_ai/write_midi.lua via scripts/windows/deploy.ps1.");
  }
  {
    std::ofstream job(job_path, std::ios::binary | std::ios::trunc);
    if (!job) {
      return make_error(command.request_id, kErrorInternal, "Could not write melody job file.");
    }
    job << params.job_text;
    if (!params.job_text.empty() && params.job_text.back() != '\n') {
      job << '\n';
    }
  }
  std::filesystem::remove(result_path, ec);
  const std::string job_str = job_path.string();
  const std::string script_str = script_path.string();
  if (SetExtState) {
    SetExtState("reaper_ai", "job_path", job_str.c_str(), false);
    SetExtState("reaper_ai", "result_path", result_path.string().c_str(), false);
  }
  const int cmd_id = AddRemoveReaScript(true, 0, script_str.c_str(), true);
  if (cmd_id == 0) {
    return make_error(command.request_id, kErrorReaperApi,
                     "AddRemoveReaScript failed for " + script_str);
  }
  Main_OnCommand(cmd_id, 0);
  if (UpdateArrange) {
    UpdateArrange();
  }
  std::string result_text;
  {
    std::ifstream result(result_path, std::ios::binary);
    if (result) {
      result_text.assign((std::istreambuf_iterator<char>(result)), std::istreambuf_iterator<char>());
    }
  }
  if (result_text.empty()) {
    return make_error(command.request_id, kErrorReaperApi,
                     "ReaScript ran but wrote no result file. Check Scripts/reaper_ai/write_midi.lua.");
  }
  const bool ok = result_text.find("ok=1") != std::string::npos;
  nlohmann::json payload = {
      {"ran", true},
      {"ok", ok},
      {"commandId", cmd_id},
      {"script", script_str},
      {"jobPath", job_str},
      {"resultPath", result_path.string()},
      {"resultText", result_text},
  };
  if (!ok) {
    payload["error"] = "ReaScript reported ok=0";
  }
  return make_ok(command.request_id, payload);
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
      "trackId", "itemId", "sectionId", "copiedSectionId", "layerTrackId", "markerId", "regionId",
      "noteId",  "fxId"};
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

Response handle_update_section(const Command& command) {
  const UpdateSectionParams& params = command.update_section;
  auto existing = find_section(params.section_id);
  if (!existing) {
    return make_error(command.request_id, kErrorSectionNotFound, "Section does not exist.");
  }

  std::optional<double> start_seconds;
  std::optional<double> end_seconds;
  TimeSpec time = params.time;
  const bool has_start = time.start.bar.has_value() || time.start_seconds.has_value();
  const bool has_length = time.length_seconds.has_value() || time.length_beats.has_value() ||
                          time.length_qn.has_value() || time.length_bars.has_value();
  if (has_start || has_length) {
    if (!has_start) {
      time.start_seconds = existing->start_seconds;
    }
    if (!has_length) {
      time.length_seconds = existing->end_seconds - existing->start_seconds;
    }
    auto resolved = resolve_time_range(time);
    if (!resolved) {
      return make_error(command.request_id, kErrorReaperApi, "Could not resolve section time range.");
    }
    start_seconds = resolved->start_seconds;
    end_seconds = resolved->start_seconds + resolved->length_seconds;
  }

  auto updated = update_section(
      params.section_id, params.name, params.section_type, start_seconds, end_seconds);
  if (!updated) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not update the section.");
  }
  return make_ok(command.request_id, section_result_json(*updated));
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

Response handle_create_midi_part(const Command& command) {
  const CreateMidiPartParams& params = command.create_midi_part;
  TimeSpec time = params.time;
  if (!time.start.bar.has_value() && !time.start_seconds.has_value()) {
    time.start.bar = 1;
    time.start.beat = 1;
    time.start.tick = 0;
  }
  time.length_bars = params.bars.value_or(kDefaultMidiPartBars);
  auto resolved = resolve_time_range(time);
  if (!resolved) {
    return make_error(command.request_id, kErrorReaperApi, "Could not resolve MIDI part time range.");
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

  MidiPartResult generated;
  if (!compile_midi_part(spec, &generated)) {
    const std::string message = generated.error.empty() ? "Could not compile MIDI part." : generated.error;
    return make_error(command.request_id, kErrorValidation, message);
  }

  const bool top_level = !undo_group_active();
  const std::string label = "AI: Create MIDI part";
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
      track = insert_named_track(generated.track_name);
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
    record.instruction = "Create MIDI part";
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"create_midi_part"};
    record.affected_ids = {track->id, item->id};
    for (const MidiNoteInfo& note : inserted) {
      record.affected_ids.push_back(note.id);
    }
    record_transaction(record);
  }

  nlohmann::json notes = nlohmann::json::array();
  for (const MidiNoteInfo& note : inserted) {
    notes.push_back(note_result(note));
  }
  nlohmann::json harmony = nlohmann::json::array();
  for (const std::string& symbol : generated.harmony) {
    harmony.push_back(symbol);
  }
  return make_ok(command.request_id, {
      {"role", generated.role},
      {"style", generated.style},
      {"trackId", track->id},
      {"itemId", item->id},
      {"trackName", track->name},
      {"noteCount", static_cast<int>(inserted.size())},
      {"startSeconds", resolved->start_seconds},
      {"lengthSeconds", resolved->length_seconds},
      {"bars", spec.bars},
      {"harmony", std::move(harmony)},
      {"notes", std::move(notes)},
      {"phrase",
       {{"start", musical_json(resolved->start)},
        {"lengthBars", spec.bars},
        {"motif", generated.phrase.motif},
        {"energy", generated.phrase.energy}}},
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

std::vector<SoundTrackState> snapshot_sound_tracks() {
  std::vector<SoundTrackState> rows;
  for (const TrackInfo& track : list_tracks()) {
    SoundTrackState row;
    row.id = track.id;
    row.name = track.name;
    row.volume = track.volume;
    for (const FxInfo& fx : list_track_fx_by_id(track.id)) {
      SoundTrackFx item;
      item.id = fx.id;
      item.index = fx.index;
      item.name = fx.name;
      item.ident = fx.ident;
      item.plugin_id = fx.plugin_id;
      item.type = fx.type;
      item.vendor = fx.vendor;
      const PluginDescription described = describe_plugin(fx.name, fx.ident);
      item.capabilities = described.capabilities;
      row.fx.push_back(item);
    }
    rows.push_back(row);
  }
  return rows;
}

int ensure_sound_fx(MediaTrack* track, const SoundAction& action) {
  if (!track) {
    return -1;
  }
  if (!action.plugin_id.empty()) {
    for (const FxInfo& fx : list_track_fx(track)) {
      if (fx.plugin_id == action.plugin_id) {
        return fx.index;
      }
    }
  }
  const std::string names[] = {action.short_name, action.plugin_name, action.ident};
  for (const std::string& name : names) {
    if (name.empty()) {
      continue;
    }
    const int existing = find_track_fx_index(track, name);
    if (existing >= 0) {
      return existing;
    }
  }
  for (const std::string& name : names) {
    if (name.empty()) {
      continue;
    }
    const int added = ensure_track_fx(track, name);
    if (added >= 0) {
      return added;
    }
  }
  return -1;
}

int best_param_for_role(MediaTrack* track, int fx_index, const std::string& role) {
  int best = -1;
  int best_score = 0;
  for (const FxParamInfo& param : list_track_fx_params(track, fx_index)) {
    const int score = param_role_score(param.name, role);
    if (score > best_score) {
      best_score = score;
      best = param.index;
    }
  }
  return best;
}

const char* sound_compile_error_code(const std::string& message) {
  if (message.find("matching") != std::string::npos) {
    return kErrorPluginNotFound;
  }
  if (message.find("plugin") != std::string::npos) {
    return kErrorCapabilityNotFound;
  }
  if (message.find("not found") != std::string::npos) {
    return kErrorTrackNotFound;
  }
  return kErrorValidation;
}

Response handle_apply_sound(const Command& command) {
  const ApplySoundParams& params = command.apply_sound;
  auto intent = sound_intent_from_name(params.intent);
  if (!intent) {
    return make_error(command.request_id, kErrorValidation, "Unknown sound intent.");
  }

  SoundSpec spec;
  spec.intent = *intent;
  spec.track_id = params.track_id;
  spec.target = params.target;
  spec.source_track_id = params.source_track_id;
  spec.source = params.source;
  spec.amount = params.amount.value_or(kDefaultSoundAmount);
  spec.plugin = params.plugin;

  const std::vector<SoundTrackState> snapshot = snapshot_sound_tracks();
  const std::vector<PluginDescription> catalog = list_installed_plugins("", kMaxInstalledPlugins);
  SoundPlan plan;
  if (!compile_sound(spec, snapshot, catalog, &plan)) {
    const std::string message = plan.error.empty() ? "Could not compile sound." : plan.error;
    return make_error(command.request_id, sound_compile_error_code(message), message);
  }

  const bool top_level = !undo_group_active();
  const std::string label = sound_undo_label(*intent);
  std::vector<std::string> affected_ids;
  if (!plan.primary_track_id.empty()) {
    affected_ids.push_back(plan.primary_track_id);
  }
  if (!plan.source_track_id.empty()) {
    affected_ids.push_back(plan.source_track_id);
  }

  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;
  nlohmann::json actions_json = nlohmann::json::array();

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    for (const SoundAction& action : plan.actions) {
      switch (action.kind) {
        case SoundActionKind::SetVolume: {
          auto updated = set_track_volume(action.track_id, action.volume);
          if (!updated) {
            failed = true;
            fail_code = kErrorTrackNotFound;
            fail_message = "REAPER did not set track volume.";
          } else {
            affected_ids.push_back(updated->id);
            actions_json.push_back(
                {{"kind", "set_volume"}, {"trackId", updated->id}, {"volume", updated->volume}});
          }
          break;
        }
        case SoundActionKind::EnsureFx: {
          MediaTrack* track = find_track_by_id(action.track_id);
          const int fx = ensure_sound_fx(track, action);
          if (fx < 0) {
            failed = true;
            fail_code = kErrorPluginNotFound;
            fail_message = "REAPER could not insert a plugin for that capability.";
          } else {
            auto info = inspect_track_fx(track, fx);
            nlohmann::json row = {
                {"kind", "ensure_fx"},
                {"trackId", action.track_id},
                {"fxIndex", fx},
                {"capability", action.capability},
                {"reuse", action.reuse},
            };
            if (info) {
              row["fxId"] = info->id;
              row["name"] = info->name;
              row["pluginId"] = info->plugin_id;
            }
            actions_json.push_back(std::move(row));
          }
          break;
        }
        case SoundActionKind::BindParam: {
          MediaTrack* track = find_track_by_id(action.track_id);
          const int fx = ensure_sound_fx(track, action);
          nlohmann::json row = {
              {"kind", "bind_param"},
              {"trackId", action.track_id},
              {"role", action.param_role},
              {"capability", action.capability},
          };
          if (fx < 0) {
            row["skipped"] = true;
            actions_json.push_back(std::move(row));
            break;
          }
          const int param_index = best_param_for_role(track, fx, action.param_role);
          if (param_index < 0) {
            row["skipped"] = true;
            row["fxIndex"] = fx;
            actions_json.push_back(std::move(row));
            break;
          }
          auto current = inspect_track_fx_param(track, fx, param_index);
          if (!current) {
            row["skipped"] = true;
            actions_json.push_back(std::move(row));
            break;
          }
          const double value = current->min + (current->max - current->min) * action.normalized;
          auto updated = set_track_fx_param(track, fx, param_index, value);
          row["fxIndex"] = fx;
          row["paramIndex"] = param_index;
          row["paramName"] = current->name;
          row["value"] = updated ? updated->value : value;
          row["skipped"] = false;
          actions_json.push_back(std::move(row));
          break;
        }
        case SoundActionKind::SetEqBand: {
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
                {"fxIndex", fx},
                {"applied", applied},
                {"freqHz", action.eq.freq_hz},
                {"gainDb", action.eq.gain_db},
            });
          }
          break;
        }
        case SoundActionKind::CopyChain: {
          const int copied = copy_track_fx_chain(action.source_track_id, action.track_id);
          if (copied < 0) {
            failed = true;
            fail_code = kErrorTrackNotFound;
            fail_message = "REAPER did not copy the FX chain.";
          } else {
            affected_ids.push_back(action.track_id);
            actions_json.push_back({
                {"kind", "copy_chain"},
                {"sourceTrackId", action.source_track_id},
                {"trackId", action.track_id},
                {"copied", copied},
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
    record.instruction = std::string("Sound: ") + sound_intent_name(*intent);
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"apply_sound"};
    record.affected_ids = affected_ids;
    record_transaction(record);
  }

  nlohmann::json slots = nlohmann::json::array();
  for (const SoundChainSlot& slot : plan.slots) {
    slots.push_back({
        {"pluginId", slot.plugin_id},
        {"name", slot.name},
        {"shortName", slot.short_name},
        {"capability", slot.capability},
        {"reuse", slot.reuse},
    });
  }
  nlohmann::json result = {
      {"intent", sound_intent_name(*intent)},
      {"amount", spec.amount},
      {"actions", std::move(actions_json)},
      {"affectedIds", affected_ids},
      {"fxChainPlan", {{"targetTrackId", plan.primary_track_id}, {"slots", std::move(slots)}}},
  };
  if (!plan.primary_track_id.empty()) {
    result["trackId"] = plan.primary_track_id;
    if (auto info = find_track_info(plan.primary_track_id)) {
      result["volume"] = info->volume;
      result["name"] = info->name;
    }
  }
  if (!plan.source_track_id.empty()) {
    result["sourceTrackId"] = plan.source_track_id;
    result["fxChainPlan"]["sourceTrackId"] = plan.source_track_id;
  }
  return make_ok(command.request_id, std::move(result));
}

nlohmann::json plugin_json(const PluginDescription& plugin) {
  return {
      {"pluginId", plugin.plugin_id},
      {"name", plugin.name},
      {"shortName", plugin.short_name},
      {"ident", plugin.ident},
      {"vendor", plugin.vendor},
      {"type", plugin.type},
      {"capabilities", plugin.capabilities},
  };
}

nlohmann::json fx_json(const FxInfo& fx) {
  nlohmann::json row = {
      {"id", fx.id},
      {"fxId", fx.id},
      {"index", fx.index},
      {"name", fx.name},
      {"ident", fx.ident},
      {"pluginId", fx.plugin_id},
      {"type", fx.type},
      {"vendor", fx.vendor},
      {"enabled", fx.enabled},
  };
  return row;
}

nlohmann::json fx_param_json(const FxParamInfo& param) {
  return {
      {"index", param.index},
      {"name", param.name},
      {"ident", param.ident},
      {"value", param.value},
      {"min", param.min},
      {"max", param.max},
      {"formatted", param.formatted},
      {"automatable", param.automatable},
  };
}

Response fx_slot_missing(const std::string& request_id, MediaTrack* track, const FxSlotParams&) {
  if (!track) {
    return make_error(request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  return make_error(request_id, kErrorFxNotFound, "FX does not exist on that track.");
}

std::optional<FxInfo> resolve_fx_slot(MediaTrack* track, const FxSlotParams& slot) {
  return find_track_fx(track, slot.fx_id, slot.index);
}

Response handle_get_installed_plugins(const Command& command) {
  const int limit = command.get_installed_plugins.limit.value_or(kMaxInstalledPlugins);
  const std::vector<PluginDescription> plugins =
      list_installed_plugins(command.get_installed_plugins.query, limit + 1);
  nlohmann::json rows = nlohmann::json::array();
  const bool truncated = static_cast<int>(plugins.size()) > limit;
  const std::size_t count = truncated ? static_cast<std::size_t>(limit) : plugins.size();
  for (std::size_t i = 0; i < count; ++i) {
    rows.push_back(plugin_json(plugins[i]));
  }
  return make_ok(command.request_id, {
      {"plugins", std::move(rows)},
      {"count", static_cast<int>(count)},
      {"truncated", truncated},
  });
}

Response handle_get_fx_chain(const Command& command) {
  MediaTrack* track = find_track_by_id(command.fx_slot.track_id);
  if (!track) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  nlohmann::json fx = nlohmann::json::array();
  for (const FxInfo& item : list_track_fx(track)) {
    fx.push_back(fx_json(item));
  }
  return make_ok(command.request_id, {
      {"trackId", command.fx_slot.track_id},
      {"fx", std::move(fx)},
  });
}

Response handle_get_fx_parameters(const Command& command) {
  MediaTrack* track = find_track_by_id(command.fx_slot.track_id);
  auto fx = resolve_fx_slot(track, command.fx_slot);
  if (!fx) {
    return fx_slot_missing(command.request_id, track, command.fx_slot);
  }
  nlohmann::json params = nlohmann::json::array();
  for (const FxParamInfo& param : list_track_fx_params(track, fx->index)) {
    params.push_back(fx_param_json(param));
  }
  nlohmann::json result = fx_json(*fx);
  result["trackId"] = command.fx_slot.track_id;
  result["parameters"] = std::move(params);
  return make_ok(command.request_id, std::move(result));
}

Response handle_insert_fx(const Command& command) {
  const InsertFxParams& params = command.insert_fx;
  if (!find_track_by_id(params.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  std::string add_name = params.name;
  std::string fallback_name;
  if (!params.ident.empty()) {
    add_name = params.ident;
    fallback_name = params.name;
  } else if (!params.plugin_id.empty()) {
    auto plugin = find_installed_plugin(params.plugin_id, "", "");
    if (!plugin) {
      return make_error(command.request_id, kErrorPluginNotFound, "Plugin is not installed.");
    }
    add_name = plugin->ident.empty() ? plugin->name : plugin->ident;
    fallback_name = plugin->short_name.empty() ? plugin->name : plugin->short_name;
  }
  auto inserted = insert_track_fx(params.track_id, add_name, params.index);
  if (!inserted && !fallback_name.empty() && fallback_name != add_name) {
    inserted = insert_track_fx(params.track_id, fallback_name, params.index);
  }
  if (!inserted && !params.name.empty() && params.name != add_name && params.name != fallback_name) {
    inserted = insert_track_fx(params.track_id, params.name, params.index);
  }
  if (!inserted) {
    return make_error(command.request_id, kErrorPluginNotFound, "REAPER could not insert that FX.");
  }
  nlohmann::json result = fx_json(*inserted);
  result["trackId"] = params.track_id;
  return make_ok(command.request_id, std::move(result));
}

Response handle_remove_fx(const Command& command) {
  MediaTrack* track = find_track_by_id(command.fx_slot.track_id);
  auto fx = resolve_fx_slot(track, command.fx_slot);
  if (!fx) {
    return fx_slot_missing(command.request_id, track, command.fx_slot);
  }
  if (!remove_track_fx(command.fx_slot.track_id, fx->index)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not remove the FX.");
  }
  return make_ok(command.request_id, {
      {"deleted", true},
      {"trackId", command.fx_slot.track_id},
      {"fxId", fx->id},
      {"index", fx->index},
  });
}

Response handle_set_fx_enabled(const Command& command, bool enabled) {
  MediaTrack* track = find_track_by_id(command.fx_slot.track_id);
  auto fx = resolve_fx_slot(track, command.fx_slot);
  if (!fx) {
    return fx_slot_missing(command.request_id, track, command.fx_slot);
  }
  if (!set_track_fx_enabled(command.fx_slot.track_id, fx->index, enabled)) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not change FX enabled state.");
  }
  auto updated = inspect_track_fx(track, fx->index);
  nlohmann::json result = fx_json(updated ? *updated : *fx);
  result["trackId"] = command.fx_slot.track_id;
  result["enabled"] = enabled;
  return make_ok(command.request_id, std::move(result));
}

Response handle_set_fx_parameter(const Command& command) {
  const SetFxParameterParams& params = command.set_fx_parameter;
  MediaTrack* track = find_track_by_id(params.track_id);
  FxSlotParams slot;
  slot.track_id = params.track_id;
  slot.fx_id = params.fx_id;
  slot.index = params.index;
  auto fx = resolve_fx_slot(track, slot);
  if (!fx) {
    return fx_slot_missing(command.request_id, track, slot);
  }
  auto current = find_track_fx_param(track, fx->index, params.param_index, params.param_name);
  if (!current) {
    return make_error(command.request_id, kErrorParamNotFound, "FX parameter does not exist.");
  }
  auto updated = set_track_fx_param(track, fx->index, current->index, *params.value);
  if (!updated) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not set the FX parameter.");
  }
  nlohmann::json result = fx_json(*fx);
  result["trackId"] = params.track_id;
  result["paramIndex"] = updated->index;
  result["paramName"] = updated->name;
  result["value"] = updated->value;
  result["min"] = updated->min;
  result["max"] = updated->max;
  result["formatted"] = updated->formatted;
  return make_ok(command.request_id, std::move(result));
}

nlohmann::json envelope_json(const EnvelopeInfo& envelope) {
  nlohmann::json points = nlohmann::json::array();
  for (const EnvelopePointInfo& point : envelope.points) {
    points.push_back({
        {"timeSeconds", point.time_seconds},
        {"value", point.value},
        {"shape", envelope_shape_name(point.shape)},
    });
  }
  return {
      {"id", envelope.id},
      {"envelopeId", envelope.id},
      {"kind", envelope.kind},
      {"trackId", envelope.track_id},
      {"fxId", envelope.fx_id},
      {"fxIndex", envelope.fx_index},
      {"fxName", envelope.fx_name},
      {"paramIndex", envelope.param_index},
      {"paramName", envelope.param_name},
      {"points", std::move(points)},
  };
}

std::optional<double> resolve_point_seconds(const TimeSpec& spec) {
  if (spec.start.bar.has_value()) {
    MusicalPosition start;
    start.bar = *spec.start.bar;
    start.beat = spec.start.beat.value_or(1);
    start.tick = spec.start.tick.value_or(0);
    return project_musical_to_seconds(start);
  }
  if (spec.start_seconds.has_value()) {
    return *spec.start_seconds;
  }
  return std::nullopt;
}

Response handle_get_automation(const Command& command) {
  const GetAutomationParams& params = command.get_automation;
  MediaTrack* track = find_track_by_id(params.track_id);
  if (!track) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }

  if (params.param_index.has_value() || !params.param_name.empty()) {
    FxSlotParams slot;
    slot.track_id = params.track_id;
    slot.fx_id = params.fx_id;
    slot.index = params.index;
    auto fx = resolve_fx_slot(track, slot);
    if (!fx) {
      return fx_slot_missing(command.request_id, track, slot);
    }
    auto param = find_track_fx_param(track, fx->index, params.param_index, params.param_name);
    if (!param) {
      return make_error(command.request_id, kErrorParamNotFound, "FX parameter does not exist.");
    }
    auto envelope = inspect_fx_param_envelope(track, fx->index, param->index, false);
    nlohmann::json envelopes = nlohmann::json::array();
    if (envelope) {
      envelopes.push_back(envelope_json(*envelope));
    }
    return make_ok(command.request_id, {{"trackId", params.track_id}, {"envelopes", std::move(envelopes)}});
  }

  std::vector<EnvelopeInfo> listed = list_track_fx_envelopes(track);
  nlohmann::json envelopes = nlohmann::json::array();
  for (const EnvelopeInfo& envelope : listed) {
    if (!params.fx_id.empty() && envelope.fx_id != params.fx_id) {
      continue;
    }
    if (params.index.has_value() && envelope.fx_index != *params.index) {
      continue;
    }
    envelopes.push_back(envelope_json(envelope));
  }
  return make_ok(command.request_id, {{"trackId", params.track_id}, {"envelopes", std::move(envelopes)}});
}

Response handle_add_automation_point(const Command& command) {
  const AddAutomationPointParams& params = command.add_automation_point;
  MediaTrack* track = find_track_by_id(params.track_id);
  if (!track) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }
  FxSlotParams slot;
  slot.track_id = params.track_id;
  slot.fx_id = params.fx_id;
  slot.index = params.index;
  auto fx = resolve_fx_slot(track, slot);
  if (!fx) {
    return fx_slot_missing(command.request_id, track, slot);
  }
  auto param = find_track_fx_param(track, fx->index, params.param_index, params.param_name);
  if (!param) {
    return make_error(command.request_id, kErrorParamNotFound, "FX parameter does not exist.");
  }
  const auto time = resolve_point_seconds(params.time);
  if (!time) {
    return make_error(command.request_id, kErrorValidation, "add_automation_point requires a start time.");
  }
  const int shape = envelope_shape_from_name(params.shape).value_or(0);
  TrackEnvelope* envelope = get_fx_param_envelope(track, fx->index, param->index, true);
  if (!envelope) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER could not create the FX envelope.");
  }

  EnvelopePointInfo point;
  point.time_seconds = *time;
  point.value = *params.value;
  point.shape = shape;
  {
    UndoBlock undo("AI: Add automation point", UNDO_STATE_ALL);
    if (!replace_envelope_points(envelope, *time, *time, {point}, false)) {
      return make_error(command.request_id, kErrorReaperApi, "REAPER did not insert the automation point.");
    }
    refresh_reaper_ui();
  }

  auto info = inspect_fx_param_envelope(track, fx->index, param->index, false);
  nlohmann::json result = info ? envelope_json(*info) : nlohmann::json::object();
  result["trackId"] = params.track_id;
  result["timeSeconds"] = *time;
  result["value"] = *params.value;
  result["shape"] = envelope_shape_name(shape);
  return make_ok(command.request_id, std::move(result));
}

bool time_spec_has_range(const TimeSpec& spec) {
  const bool start = spec.start.bar.has_value() || spec.start_seconds.has_value();
  const bool length = spec.length_seconds.has_value() || spec.length_beats.has_value() ||
                      spec.length_qn.has_value() || spec.length_bars.has_value();
  return start && length;
}

double seconds_for_bars_before(double at_seconds, double bars) {
  const TimeSignature ts = project_time_signature_at(std::max(0.0, at_seconds));
  const double at_qn = project_seconds_to_qn(std::max(0.0, at_seconds));
  const double start_qn = std::max(0.0, at_qn - bars_to_qn(bars, ts));
  return project_qn_to_seconds(start_qn);
}

double seconds_for_bars_from(double at_seconds, double bars) {
  const TimeSignature ts = project_time_signature_at(std::max(0.0, at_seconds));
  const double at_qn = project_seconds_to_qn(std::max(0.0, at_seconds));
  return project_qn_to_seconds(at_qn + bars_to_qn(bars, ts));
}

Response handle_apply_effect_automation(const Command& command) {
  const ApplyEffectAutomationParams& params = command.apply_effect_automation;
  auto intent = automation_intent_from_name(params.intent);
  if (!intent) {
    return make_error(command.request_id, kErrorValidation, "Unknown effect automation intent.");
  }

  double start_seconds = 0.0;
  double end_seconds = 0.0;
  double hold_end = -1.0;

  if (time_spec_has_range(params.time)) {
    auto resolved = resolve_time_range(params.time);
    if (!resolved) {
      return make_error(command.request_id, kErrorValidation, "Could not resolve the automation time range.");
    }
    start_seconds = resolved->start_seconds;
    end_seconds = resolved->start_seconds + resolved->length_seconds;
  } else if (!params.section_id.empty() || !params.section_type.empty()) {
    TransformSectionParams section_params;
    section_params.section_id = params.section_id;
    section_params.section_type = params.section_type;
    section_params.occurrence = params.occurrence;
    auto section = resolve_transform_section(section_params);
    if (!section) {
      return make_error(command.request_id, kErrorSectionNotFound, "Section does not exist.");
    }
    if (*intent == AutomationIntent::OnlyInSection) {
      start_seconds = section->start_seconds;
      end_seconds = section->end_seconds;
    } else if (*intent == AutomationIntent::RiseFeedback) {
      const double bars = params.bars.value_or(kDefaultFeedbackBars);
      start_seconds = seconds_for_bars_before(section->end_seconds, bars);
      end_seconds = section->end_seconds;
      if (end_seconds <= start_seconds + 1e-4) {
        start_seconds = section->start_seconds;
        end_seconds = section->end_seconds;
      }
    } else {
      const double bars = params.bars.value_or(kDefaultAutomationLeadBars);
      start_seconds = seconds_for_bars_before(section->start_seconds, bars);
      end_seconds = section->start_seconds;
      hold_end = section->end_seconds;
      if (end_seconds <= start_seconds + 1e-4) {
        start_seconds = section->start_seconds;
        end_seconds = std::min(section->end_seconds, seconds_for_bars_from(section->start_seconds, bars));
        hold_end = section->end_seconds;
      }
    }
  } else if (*intent == AutomationIntent::RiseFeedback && params.bars.has_value()) {
    const double bars = *params.bars;
    end_seconds = project_length_seconds();
    start_seconds = seconds_for_bars_before(end_seconds, bars);
    if (end_seconds <= start_seconds + 1e-4) {
      start_seconds = 0.0;
      end_seconds = seconds_for_bars_from(0.0, bars);
    }
  } else {
    return make_error(command.request_id, kErrorValidation, "Could not resolve the automation time range.");
  }

  if (end_seconds <= start_seconds) {
    return make_error(command.request_id, kErrorValidation, "Automation range end must be after start.");
  }

  AutomationSpec spec;
  spec.intent = *intent;
  spec.track_id = params.track_id;
  spec.target = params.target;
  spec.plugin = params.plugin;
  spec.fx_id = params.fx_id;
  spec.amount = params.amount.value_or(kDefaultAutomationAmount);
  spec.start_seconds = start_seconds;
  spec.end_seconds = end_seconds;
  spec.hold_end_seconds = hold_end;
  spec.replace = params.policy != "overlay";

  const std::vector<SoundTrackState> snapshot = snapshot_sound_tracks();
  const std::vector<PluginDescription> catalog = list_installed_plugins("", kMaxInstalledPlugins);
  AutomationPlan plan;
  if (!compile_automation(spec, snapshot, catalog, &plan)) {
    const std::string message = plan.error.empty() ? "Could not compile effect automation." : plan.error;
    return make_error(command.request_id, sound_compile_error_code(message), message);
  }

  const bool top_level = !undo_group_active();
  const std::string label = automation_undo_label(*intent);
  std::vector<std::string> affected_ids{plan.track_id};

  MediaTrack* track = find_track_by_id(plan.track_id);
  if (!track) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }

  SoundAction plugin_action;
  plugin_action.track_id = plan.track_id;
  plugin_action.plugin_id = plan.plugin_id;
  plugin_action.plugin_name = plan.plugin_name;
  plugin_action.short_name = plan.short_name;
  plugin_action.ident = plan.ident;

  nlohmann::json actions_json = nlohmann::json::array();
  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;
  nlohmann::json envelope_result;

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    const int fx = ensure_sound_fx(track, plugin_action);
    if (fx < 0) {
      failed = true;
      fail_code = kErrorPluginNotFound;
      fail_message = "REAPER could not insert a plugin for that capability.";
    } else {
      auto fx_info = inspect_track_fx(track, fx);
      actions_json.push_back({
          {"kind", "ensure_fx"},
          {"trackId", plan.track_id},
          {"fxIndex", fx},
          {"fxId", fx_info ? fx_info->id : ""},
          {"capability", plan.capability},
          {"reuse", plan.reuse},
      });
      const int param_index = best_param_for_role(track, fx, plan.param_role);
      if (param_index < 0) {
        failed = true;
        fail_code = kErrorParamNotFound;
        fail_message = "No automatable parameter matched that effect role.";
      } else {
        auto current = inspect_track_fx_param(track, fx, param_index);
        if (!current) {
          failed = true;
          fail_code = kErrorParamNotFound;
          fail_message = "FX parameter does not exist.";
        } else {
          TrackEnvelope* envelope = get_fx_param_envelope(track, fx, param_index, true);
          if (!envelope) {
            failed = true;
            fail_message = "REAPER could not create the FX envelope.";
          } else {
            const double span = current->max - current->min;
            double current_norm = 0.0;
            if (std::isfinite(span) && std::fabs(span) > 1e-12) {
              current_norm = (current->value - current->min) / span;
            }
            current_norm = std::min(1.0, std::max(0.0, current_norm));
            double target_norm = 0.0;
            for (const AutomationPointSpec& spec_point : plan.points) {
              if (!spec_point.from_current) {
                target_norm = std::max(target_norm, spec_point.normalized);
              }
            }
            std::vector<EnvelopePointInfo> points;
            for (const AutomationPointSpec& spec_point : plan.points) {
              EnvelopePointInfo point;
              point.time_seconds = spec_point.time_seconds;
              point.value = spec_point.normalized;
              point.shape = 0;
              if (spec_point.from_current) {
                double start_norm = current_norm;
                if (start_norm >= target_norm - 0.05) {
                  start_norm = std::max(0.0, target_norm - 0.35);
                }
                point.value = start_norm;
              }
              points.push_back(point);
            }
            const double write_end = hold_end > end_seconds ? hold_end : end_seconds;
            if (!replace_envelope_points(envelope, start_seconds, write_end, points, plan.replace)) {
              failed = true;
              fail_message = "REAPER did not write automation points.";
            } else {
              auto info = inspect_fx_param_envelope(track, fx, param_index, false);
              if (info) {
                envelope_result = envelope_json(*info);
              }
              nlohmann::json written = nlohmann::json::array();
              for (const EnvelopePointInfo& point : points) {
                written.push_back({
                    {"timeSeconds", point.time_seconds},
                    {"value", point.value},
                    {"shape", "linear"},
                });
              }
              actions_json.push_back({
                  {"kind", "automate_param"},
                  {"trackId", plan.track_id},
                  {"fxIndex", fx},
                  {"paramIndex", param_index},
                  {"paramName", current->name},
                  {"role", plan.param_role},
                  {"points", std::move(written)},
              });
            }
          }
        }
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
    record.instruction = std::string("Effect automation: ") + automation_intent_name(*intent);
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"apply_effect_automation"};
    record.affected_ids = affected_ids;
    record_transaction(record);
  }

  nlohmann::json result = {
      {"intent", automation_intent_name(*intent)},
      {"trackId", plan.track_id},
      {"amount", spec.amount},
      {"startSeconds", start_seconds},
      {"endSeconds", end_seconds},
      {"capability", plan.capability},
      {"paramRole", plan.param_role},
      {"policy", plan.replace ? "replace" : "overlay"},
      {"actions", std::move(actions_json)},
      {"affectedIds", affected_ids},
      {"automationPlan",
       {{"targetTrackId", plan.track_id},
        {"capability", plan.capability},
        {"paramRole", plan.param_role},
        {"startSeconds", start_seconds},
        {"endSeconds", end_seconds}}},
  };
  if (hold_end > end_seconds) {
    result["holdEndSeconds"] = hold_end;
  }
  if (!envelope_result.is_null() && !envelope_result.empty()) {
    result["envelope"] = envelope_result;
    result["envelopeId"] = envelope_result.value("id", "");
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
    case CommandType::GetProjectSnapshot:
      return handle_get_project_snapshot(command);
    case CommandType::GetSelectedContext:
      return handle_get_selected_context(command);
    case CommandType::GetSectionContext:
      return handle_get_section_context(command);
    case CommandType::RunReaScript:
      return handle_run_reascript(command);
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
    case CommandType::UpdateSection:
      return handle_update_section(command);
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
    case CommandType::CreateMidiPart:
      return handle_create_midi_part(command);
    case CommandType::CreateAccompaniment:
      return handle_create_accompaniment(command);
    case CommandType::TransformSection:
      return handle_transform_section(command);
    case CommandType::ApplyMix:
      return handle_apply_mix(command);
    case CommandType::ApplySound:
      return handle_apply_sound(command);
    case CommandType::GetInstalledPlugins:
      return handle_get_installed_plugins(command);
    case CommandType::GetFxChain:
      return handle_get_fx_chain(command);
    case CommandType::GetFxParameters:
      return handle_get_fx_parameters(command);
    case CommandType::InsertFx:
      return handle_insert_fx(command);
    case CommandType::RemoveFx:
      return handle_remove_fx(command);
    case CommandType::EnableFx:
      return handle_set_fx_enabled(command, true);
    case CommandType::DisableFx:
      return handle_set_fx_enabled(command, false);
    case CommandType::SetFxParameter:
      return handle_set_fx_parameter(command);
    case CommandType::GetAutomation:
      return handle_get_automation(command);
    case CommandType::AddAutomationPoint:
      return handle_add_automation_point(command);
    case CommandType::ApplyEffectAutomation:
      return handle_apply_effect_automation(command);
  }
  return make_error(command.request_id, kErrorUnknownCommand, "Unknown command type.");
}

}  // namespace rpos
