#include "executor/handlers.h"

#include "analysis/mix.h"
#include "commands/refs.h"
#include "commands/section_type.h"
#include "commands/validator.h"
#include "music/progression.h"
#include "music/scale.h"
#include "plugins/capabilities.h"
#include "plugins/download.h"
#include "plugins/install.h"
#include "utility/sha256.h"
#include "production/accompaniment.h"
#include "production/arrangement.h"
#include "production/midi_part.h"
#include "production/mixing.h"
#include "production/mastering.h"
#include "dsp/graph.h"
#include "dsp/jsfx.h"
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
#include "reaper/render.h"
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
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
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
  nlohmann::json result = {
      {"ok", true},
      {"extension", kExtensionName},
      {"version", kExtensionVersion},
  };
  if (GetResourcePath) {
    const char* resource = GetResourcePath();
    if (resource && resource[0]) {
      result["resourcePath"] = resource;
    }
  }
  return make_ok(command.request_id, result);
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
  transport_play(command.play.start_seconds);
  const TransportInfo transport = inspect_transport();
  nlohmann::json result = {
      {"playing", transport.playing},
      {"paused", transport.paused},
      {"recording", transport.recording},
  };
  if (command.play.start_seconds.has_value()) {
    result["startSeconds"] = *command.play.start_seconds;
  }
  return make_ok(command.request_id, result);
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

void fill_mix_scope(MixTargetParams* target) {
  if (!target || !target->scope.empty()) {
    return;
  }
  if (!target->section_id.empty() || !target->section_type.empty()) {
    target->scope = "section";
  } else if (target->end_seconds.has_value() || target->time.start.bar.has_value() ||
             target->time.start_seconds.has_value() || target->time.length_seconds.has_value() ||
             target->time.length_beats.has_value() || target->time.length_qn.has_value() ||
             target->time.length_bars.has_value()) {
    target->scope = "range";
  } else {
    target->scope = "entire";
  }
}

struct MixScopeRange {
  std::string scope;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
  std::string section_id;
};

std::optional<Response> resolve_mix_scope(const Command& command, MixTargetParams target, MixScopeRange* out) {
  fill_mix_scope(&target);
  MixScopeRange range;
  range.scope = target.scope;
  if (target.scope == "entire") {
    range.start_seconds = 0.0;
    range.end_seconds = project_length_seconds();
    if (range.end_seconds <= range.start_seconds + 0.05) {
      return make_error(command.request_id, kErrorSilentRender, "Project has no length to render.");
    }
  } else if (target.scope == "selection") {
    if (!GetSet_LoopTimeRange2) {
      return make_error(command.request_id, kErrorReaperApi, "GetSet_LoopTimeRange2 is unavailable.");
    }
    double start = 0.0;
    double end = 0.0;
    GetSet_LoopTimeRange2(nullptr, false, false, &start, &end, false);
    if (end <= start + 0.05) {
      return make_error(command.request_id, kErrorValidation, "Time selection is empty.");
    }
    range.start_seconds = start;
    range.end_seconds = end;
  } else if (target.scope == "section") {
    TransformSectionParams lookup;
    lookup.section_id = target.section_id;
    lookup.section_type = target.section_type;
    lookup.occurrence = target.occurrence;
    auto section = resolve_transform_section(lookup);
    if (!section) {
      return make_error(command.request_id, kErrorSectionNotFound, "Section does not exist.");
    }
    range.section_id = section->id;
    range.start_seconds = section->start_seconds;
    range.end_seconds = section->end_seconds;
    if (range.end_seconds <= range.start_seconds + 0.05) {
      return make_error(command.request_id, kErrorValidation, "Section has no length to render.");
    }
  } else if (target.scope == "range") {
    TimeSpec spec = target.time;
    if (target.end_seconds.has_value()) {
      double start = 0.0;
      if (spec.start_seconds.has_value()) {
        start = *spec.start_seconds;
      } else if (spec.start.bar.has_value()) {
        MusicalPosition pos;
        pos.bar = *spec.start.bar;
        pos.beat = spec.start.beat.value_or(1);
        pos.tick = spec.start.tick.value_or(0);
        start = project_musical_to_seconds(pos);
      } else {
        return make_error(command.request_id, kErrorValidation, "Range mix target is missing a start.");
      }
      spec.start_seconds = start;
      spec.start = {};
      spec.length_seconds = *target.end_seconds - start;
      spec.length_beats.reset();
      spec.length_qn.reset();
      spec.length_bars.reset();
    }
    auto resolved = resolve_time_range(spec);
    if (!resolved) {
      return make_error(command.request_id, kErrorValidation, "Could not resolve mix time range.");
    }
    range.start_seconds = resolved->start_seconds;
    range.end_seconds = resolved->start_seconds + resolved->length_seconds;
    if (range.end_seconds <= range.start_seconds + 0.05) {
      return make_error(command.request_id, kErrorValidation, "Mix time range is empty.");
    }
  } else {
    return make_error(command.request_id, kErrorValidation, "Unknown mix scope.");
  }
  *out = range;
  return std::nullopt;
}

Response analysis_from_render(const Command& command, const MixScopeRange& range) {
  std::string error;
  auto path = render_master_range(range.start_seconds, range.end_seconds, &error);
  if (!path) {
    const char* code = (error.find("silent") != std::string::npos || error.find("empty") != std::string::npos)
                           ? kErrorSilentRender
                           : kErrorRenderFailed;
    return make_error(command.request_id, code, error.empty() ? "Native render failed." : error);
  }
  MixAnalysis analysis = analyze_wav_file(*path);
  if (!analysis.ok) {
    if (analysis.silent) {
      return make_error(command.request_id, kErrorSilentRender,
                        analysis.error.empty() ? "Render is silent." : analysis.error);
    }
    return make_error(command.request_id, kErrorAudioRead,
                      analysis.error.empty() ? "Could not analyze rendered WAV." : analysis.error);
  }
  nlohmann::json result = mix_analysis_json(analysis);
  result["scope"] = range.scope;
  result["startSeconds"] = range.start_seconds;
  result["endSeconds"] = range.end_seconds;
  result["renderPath"] = *path;
  if (!range.section_id.empty()) {
    result["sectionId"] = range.section_id;
  }
  return make_ok(command.request_id, std::move(result));
}

Response handle_analyze_mix(const Command& command) {
  MixScopeRange range;
  if (auto error = resolve_mix_scope(command, command.analyze_mix.target, &range)) {
    return *error;
  }
  return analysis_from_render(command, range);
}

Response handle_compare_mix(const Command& command) {
  MixScopeRange a_range;
  MixScopeRange b_range;
  if (auto error = resolve_mix_scope(command, command.compare_mix.a, &a_range)) {
    return *error;
  }
  if (auto error = resolve_mix_scope(command, command.compare_mix.b, &b_range)) {
    return *error;
  }
  const Response a_response = analysis_from_render(command, a_range);
  if (!a_response.success) {
    return a_response;
  }
  const Response b_response = analysis_from_render(command, b_range);
  if (!b_response.success) {
    return b_response;
  }
  const MixAnalysis a = analyze_wav_file(a_response.result.value("renderPath", std::string()));
  const MixAnalysis b = analyze_wav_file(b_response.result.value("renderPath", std::string()));
  MixComparison comparison = compare_mix_analysis(a, b, command.compare_mix.intent);
  if (!comparison.ok) {
    if (a.silent || b.silent) {
      return make_error(command.request_id, kErrorSilentRender,
                        comparison.error.empty() ? "A or B render is silent." : comparison.error);
    }
    return make_error(command.request_id, kErrorAudioRead,
                      comparison.error.empty() ? "Mix comparison failed." : comparison.error);
  }
  nlohmann::json result = mix_comparison_json(comparison);
  result["a"] = a_response.result;
  result["b"] = b_response.result;
  result["before"] = a_response.result;
  result["after"] = b_response.result;
  result["aScope"] = a_range.scope;
  result["bScope"] = b_range.scope;
  result["aStartSeconds"] = a_range.start_seconds;
  result["aEndSeconds"] = a_range.end_seconds;
  result["bStartSeconds"] = b_range.start_seconds;
  result["bEndSeconds"] = b_range.end_seconds;
  return make_ok(command.request_id, std::move(result));
}

nlohmann::json master_fx_list_json() {
  nlohmann::json fx = nlohmann::json::array();
  for (const FxInfo& item : list_master_fx()) {
    fx.push_back(fx_json(item));
  }
  return fx;
}

bool set_master_fx_param_fallback(MediaTrack* track, int fx_index, const std::string& needle, double value) {
  if (set_track_fx_param_by_name(track, fx_index, needle, value)) {
    return true;
  }
  if (needle == "ceiling") {
    return set_track_fx_param_by_name(track, fx_index, "output", value) ||
           set_track_fx_param_by_name(track, fx_index, "limit", value);
  }
  return false;
}

Response handle_apply_master(const Command& command) {
  const ApplyMasterParams& params = command.apply_master;
  auto intent = master_intent_from_name(params.intent);
  if (!intent) {
    return make_error(command.request_id, kErrorValidation, "Unknown master intent.");
  }
  if (!GetMasterTrack) {
    return make_error(command.request_id, kErrorReaperApi, "GetMasterTrack is unavailable.");
  }
  MediaTrack* master = GetMasterTrack(nullptr);
  if (!master) {
    return make_error(command.request_id, kErrorReaperApi, "Master track is unavailable.");
  }

  MixScopeRange range;
  if (auto error = resolve_mix_scope(command, params.target, &range)) {
    return *error;
  }
  const Response before_response = analysis_from_render(command, range);
  if (!before_response.success) {
    return before_response;
  }
  const MixAnalysis before = analyze_wav_file(before_response.result.value("renderPath", std::string()));
  if (!before.ok) {
    if (before.silent) {
      return make_error(command.request_id, kErrorSilentRender,
                        before.error.empty() ? "Render is silent." : before.error);
    }
    return make_error(command.request_id, kErrorAudioRead,
                      before.error.empty() ? "Could not analyze rendered WAV." : before.error);
  }

  MasterPlan plan;
  if (!compile_master(before, *intent, inspect_master().volume, params.keep_dynamic, &plan)) {
    return make_error(command.request_id, kErrorValidation,
                      plan.error.empty() ? "Could not compile master plan." : plan.error);
  }

  const bool dry_run = params.dry_run.value_or(false);
  nlohmann::json result = master_plan_json(plan);
  result["dryRun"] = dry_run;
  result["before"] = before_response.result;
  result["masterFxBefore"] = master_fx_list_json();
  result["scope"] = range.scope;
  result["startSeconds"] = range.start_seconds;
  result["endSeconds"] = range.end_seconds;
  if (!range.section_id.empty()) {
    result["sectionId"] = range.section_id;
  }

  if (dry_run) {
    result["executed"] = false;
    result["verified"] = false;
    result["intentPassed"] = false;
    return make_ok(command.request_id, std::move(result));
  }

  const bool top_level = !undo_group_active();
  const std::string label = master_undo_label(*intent);
  bool failed = false;
  std::string fail_code = kErrorReaperApi;
  std::string fail_message;
  nlohmann::json actions_json = nlohmann::json::array();

  {
    UndoBlock undo(label.c_str(), UNDO_STATE_ALL);
    for (const MasterAction& action : plan.actions) {
      switch (action.kind) {
        case MasterActionKind::SetMasterVolume: {
          auto updated = set_master_volume(action.volume);
          if (!updated) {
            failed = true;
            fail_message = "REAPER did not set master volume.";
          } else {
            actions_json.push_back(
                {{"kind", "set_master_volume"}, {"volume", *updated}, {"applied", true}});
          }
          break;
        }
        case MasterActionKind::EnsureFx: {
          const int fx = ensure_track_fx(master, action.fx_name);
          if (fx < 0) {
            failed = true;
            fail_code = kErrorPluginNotFound;
            fail_message = "REAPER did not insert " + action.fx_name + " on the master track.";
          } else {
            actions_json.push_back({
                {"kind", "ensure_fx"},
                {"fxName", action.fx_name},
                {"fxIndex", fx},
                {"applied", true},
            });
          }
          break;
        }
        case MasterActionKind::SetFxParam: {
          const int fx = find_track_fx_index(master, action.fx_name);
          const bool applied =
              fx >= 0 && set_master_fx_param_fallback(master, fx, action.param_name, action.param_value);
          actions_json.push_back({
              {"kind", "set_fx_param"},
              {"fxName", action.fx_name},
              {"param", action.param_name},
              {"applied", applied},
          });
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

  const Response after_response = analysis_from_render(command, range);
  if (!after_response.success) {
    return after_response;
  }
  const MixAnalysis after = analyze_wav_file(after_response.result.value("renderPath", std::string()));
  const MasterVerification verification = verify_master(before, after, plan);
  nlohmann::json verified = master_verification_json(verification);

  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = std::string("Master: ") + master_intent_name(*intent);
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"apply_master"};
    record_transaction(record);
  }

  result["executed"] = true;
  result["actions"] = std::move(actions_json);
  result["after"] = after_response.result;
  result["delta"] = verified["delta"];
  result["evidence"] = verified["evidence"];
  result["failures"] = verified["failures"];
  result["intentPassed"] = verification.intent_passed;
  result["verified"] = verification.intent_passed;
  result["masterFxAfter"] = master_fx_list_json();
  result["undoLabel"] = label;
  return make_ok(command.request_id, std::move(result));
}

Response handle_validate_dsp_graph(const Command& command) {
  const DspValidation validation = validate_dsp_graph_json(command.validate_dsp_graph.graph);
  nlohmann::json result = dsp_validation_json(validation);
  if (!validation.ok) {
    return make_error(command.request_id, kErrorDspGraphInvalid,
                      validation.error.empty() ? "DSP graph is invalid." : validation.error);
  }
  return make_ok(command.request_id, std::move(result));
}

std::string jsfx_add_name(const std::string& value) {
  std::string out = value;
  for (char& c : out) {
    if (c == '\\') {
      c = '/';
    }
  }
  return out;
}

bool write_text_file(const std::filesystem::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    return false;
  }
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.flush();
  return static_cast<bool>(out);
}

std::optional<FxInfo> insert_jsfx_effect(const std::string& track_id, const JsfxCompile& compiled,
                                         const std::filesystem::path& jsfx_path,
                                         const std::optional<int>& index) {
  MediaTrack* track = find_track_by_id(track_id);
  if (!track || !TrackFX_AddByName) {
    return std::nullopt;
  }
  int instantiate = -1;
  if (index.has_value()) {
    instantiate = -1000 - *index;
  }
  const std::string posix_path = jsfx_add_name(jsfx_path.generic_string());
  const std::vector<std::string> names = {
      "JS:" + compiled.relative_path,
      "JS:" + compiled.relative_path + ".jsfx",
      std::string("JS:\"") + compiled.relative_path + "\"",
      "JS:" + compiled.slug,
      "JS:" + compiled.slug + ".jsfx",
      "JS:" + compiled.desc,
      posix_path,
      std::string("JS:") + posix_path,
  };
  for (const std::string& name : names) {
    int added = TrackFX_AddByName(track, name.c_str(), false, instantiate);
    if (added < 0 && instantiate != -1) {
      added = TrackFX_AddByName(track, name.c_str(), false, -1);
    }
    if (added >= 0) {
      refresh_reaper_ui();
      return inspect_track_fx(track, added);
    }
  }
  return std::nullopt;
}

nlohmann::json generated_macro_list(MediaTrack* track, int fx_index, const std::vector<JsfxSlider>& sliders) {
  nlohmann::json macros = nlohmann::json::array();
  for (const JsfxSlider& slot : sliders) {
    nlohmann::json row = {
        {"name", slot.name},
        {"slider", slot.index},
        {"mapping", slot.mapping},
    };
    auto param = find_track_fx_param(track, fx_index, std::nullopt, slot.name);
    if (param) {
      row["value"] = param->value;
      row["min"] = param->min;
      row["max"] = param->max;
      row["paramIndex"] = param->index;
      row["formatted"] = param->formatted;
    } else {
      row["value"] = slot.default_value;
      row["min"] = slot.min;
      row["max"] = slot.max;
    }
    macros.push_back(std::move(row));
  }
  return macros;
}

Response handle_insert_generated_fx(const Command& command) {
  const InsertGeneratedFxParams& params = command.insert_generated_fx;
  if (!find_track_by_id(params.track_id)) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }

  nlohmann::json graph_json = params.graph;
  if (!graph_json.is_object() || !graph_json.contains("nodes")) {
    graph_json = preset_dsp_graph_json(params.intent);
  }
  if (!graph_json.is_object() || !graph_json.contains("nodes")) {
    return make_error(command.request_id, kErrorValidation,
                      "insert_generated_fx.intent is not a known DSP preset.");
  }

  const JsfxCompile compiled = compile_dsp_graph_json_to_jsfx(graph_json);
  if (!compiled.ok) {
    return make_error(command.request_id, kErrorDspGraphInvalid,
                      compiled.error.empty() ? "DSP graph is invalid." : compiled.error);
  }

  MediaTrack* source_track = nullptr;
  if (compiled.sidechain_count > 0) {
    if (params.source_track_id.empty()) {
      return make_error(command.request_id, kErrorValidation,
                        "insert_generated_fx.sourceTrackId is required for sidechain graphs.");
    }
    if (params.source_track_id == params.track_id) {
      return make_error(command.request_id, kErrorValidation,
                        "insert_generated_fx.sourceTrackId must differ from trackId.");
    }
    source_track = find_track_by_id(params.source_track_id);
    if (!source_track) {
      return make_error(command.request_id, kErrorTrackNotFound, "Sidechain source track does not exist.");
    }
  }

  if (!GetResourcePath) {
    return make_error(command.request_id, kErrorReaperApi, "GetResourcePath is unavailable.");
  }
  const char* resource = GetResourcePath();
  if (!resource || !resource[0]) {
    return make_error(command.request_id, kErrorReaperApi, "GetResourcePath returned empty.");
  }

  const std::filesystem::path dir =
      std::filesystem::path(resource) / "Effects" / "reaper_production_os" / "generated";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  if (ec) {
    return make_error(command.request_id, kErrorReaperApi,
                      "Could not create Effects/reaper_production_os/generated.");
  }
  const std::filesystem::path jsfx_path = dir / (compiled.slug + ".jsfx");
  const std::filesystem::path sidecar_path = dir / (compiled.slug + ".graph.json");
  nlohmann::json sidecar = {
      {"graph", graph_json},
      {"sourceHash", compiled.hash},
      {"slug", compiled.slug},
      {"relativePath", compiled.relative_path},
      {"name", compiled.desc},
  };
  nlohmann::json slider_json = nlohmann::json::array();
  for (const JsfxSlider& slot : compiled.sliders) {
    slider_json.push_back({
        {"index", slot.index},
        {"name", slot.name},
        {"min", slot.min},
        {"max", slot.max},
        {"default", slot.default_value},
        {"mapping", slot.mapping},
    });
  }
  sidecar["sliders"] = std::move(slider_json);

  if (!write_text_file(jsfx_path, compiled.source) || !write_text_file(sidecar_path, sidecar.dump(2))) {
    return make_error(command.request_id, kErrorReaperApi, "Could not write generated JSFX.");
  }

  const bool top_level = !undo_group_active();
  const bool reactive = compiled.sidechain_count > 0;
  const char* label = reactive ? "AI: Insert reactive FX" : "AI: Insert generated FX";
  std::optional<FxInfo> inserted;
  int send_index = -1;
  {
    UndoBlock undo(label, UNDO_STATE_ALL);
    if (reactive) {
      MediaTrack* dest = find_track_by_id(params.track_id);
      send_index = ensure_sidechain_send(source_track, dest, 2);
    }
    if (!reactive || send_index >= 0) {
      inserted = insert_jsfx_effect(params.track_id, compiled, jsfx_path, params.index);
    }
  }
  if (reactive && send_index < 0) {
    std::filesystem::remove(jsfx_path, ec);
    std::filesystem::remove(sidecar_path, ec);
    return make_error(command.request_id, kErrorReaperApi, "Could not create the sidechain send.");
  }
  if (!inserted) {
    std::filesystem::remove(jsfx_path, ec);
    std::filesystem::remove(sidecar_path, ec);
    return make_error(command.request_id, kErrorPluginNotFound,
                      "REAPER could not insert the generated JSFX.");
  }

  MediaTrack* track = find_track_by_id(params.track_id);
  nlohmann::json result = fx_json(*inserted);
  result["trackId"] = params.track_id;
  result["ok"] = true;
  result["graphId"] = compiled.validation.graph_id;
  result["graphName"] = compiled.desc;
  result["slug"] = compiled.slug;
  result["relativePath"] = compiled.relative_path;
  result["sourceHash"] = compiled.hash;
  result["emittedJsfx"] = true;
  result["reactive"] = reactive;
  result["sidechainCount"] = compiled.sidechain_count;
  result["macros"] = generated_macro_list(track, inserted->index, compiled.sliders);
  result["undoLabel"] = label;
  if (reactive) {
    result["sourceTrackId"] = params.source_track_id;
    result["sendIndex"] = send_index;
    result["destChannel"] = 2;
  }
  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = std::string(reactive ? "Insert reactive FX: " : "Insert generated FX: ") + compiled.desc;
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"insert_generated_fx"};
    record.affected_ids = {params.track_id, inserted->id};
    if (reactive) {
      record.affected_ids.push_back(params.source_track_id);
    }
    record_transaction(record);
  }
  return make_ok(command.request_id, std::move(result));
}

Response handle_set_effect_macro(const Command& command) {
  const SetEffectMacroParams& params = command.set_effect_macro;
  MediaTrack* track = find_track_by_id(params.track_id);
  if (!track) {
    return make_error(command.request_id, kErrorTrackNotFound, "Track does not exist.");
  }

  std::optional<FxInfo> fx;
  if (!params.fx_id.empty() || params.index.has_value()) {
    FxSlotParams slot;
    slot.track_id = params.track_id;
    slot.fx_id = params.fx_id;
    slot.index = params.index;
    fx = resolve_fx_slot(track, slot);
    if (!fx) {
      return fx_slot_missing(command.request_id, track, slot);
    }
  } else {
    const std::vector<FxInfo> chain = list_track_fx(track);
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      if (find_track_fx_param(track, it->index, std::nullopt, params.macro)) {
        fx = *it;
        break;
      }
    }
    if (!fx) {
      return make_error(command.request_id, kErrorFxNotFound,
                        "No generated FX with that macro was found on the track.");
    }
  }

  auto current = find_track_fx_param(track, fx->index, std::nullopt, params.macro);
  if (!current) {
    return make_error(command.request_id, kErrorParamNotFound, "Effect macro does not exist.");
  }

  const double span = current->max - current->min;
  double next = current->value;
  if (params.value.has_value()) {
    next = *params.value;
  } else if (params.delta.has_value()) {
    next = current->value + *params.delta * (std::abs(span) > 1e-12 ? span : 1.0);
  } else {
    const double amount = params.amount.value_or(0.15);
    next = current->value + amount * (std::abs(span) > 1e-12 ? span : 1.0);
  }

  const bool top_level = !undo_group_active();
  const char* label = "AI: Set effect macro";
  std::optional<FxParamInfo> updated;
  {
    UndoBlock undo(label, UNDO_STATE_ALL);
    updated = set_track_fx_param(track, fx->index, current->index, next);
  }
  if (!updated) {
    return make_error(command.request_id, kErrorReaperApi, "REAPER did not set the effect macro.");
  }

  nlohmann::json result = fx_json(*fx);
  result["trackId"] = params.track_id;
  result["macro"] = params.macro;
  result["paramIndex"] = updated->index;
  result["paramName"] = updated->name;
  result["value"] = updated->value;
  result["previousValue"] = current->value;
  result["min"] = updated->min;
  result["max"] = updated->max;
  result["formatted"] = updated->formatted;
  result["undoLabel"] = label;
  if (top_level) {
    TransactionRecord record;
    record.id = std::string("txn_") + make_uuid();
    record.instruction = std::string("Set effect macro: ") + params.macro;
    record.undo_label = label;
    record.status = "committed";
    record.command_types = {"set_effect_macro"};
    record.affected_ids = {params.track_id, fx->id};
    record_transaction(record);
  }
  return make_ok(command.request_id, std::move(result));
}

bool plugin_visible_in_registry(const PluginAllowlistEntry& entry) {
  if (find_installed_plugin("", "", entry.file_name)) {
    return true;
  }
  const std::string stem = std::filesystem::path(entry.file_name).stem().string();
  return static_cast<bool>(find_installed_plugin("", "", stem));
}

void refresh_plugin_registry(nlohmann::json* result) {
  if (EnumInstalledFX) {
    const char* name = nullptr;
    const char* ident = nullptr;
    EnumInstalledFX(-1, &name, &ident);
    (*result)["rescanned"] = true;
  } else {
    (*result)["rescanned"] = false;
  }
  if (NamedCommandLookup && Main_OnCommand) {
    const int cmd = NamedCommandLookup("_SWS_RESCANFX");
    if (cmd > 0) {
      Main_OnCommand(cmd, 0);
      (*result)["namedScan"] = "_SWS_RESCANFX";
    }
  }
}

std::filesystem::path require_resource_path(const Command& command, Response* error) {
  if (!GetResourcePath) {
    *error = make_error(command.request_id, kErrorReaperApi, "GetResourcePath is unavailable.");
    return {};
  }
  const char* resource = GetResourcePath();
  if (!resource || !resource[0]) {
    *error = make_error(command.request_id, kErrorReaperApi, "GetResourcePath returned empty.");
    return {};
  }
  return std::filesystem::path(resource);
}

Response handle_get_plugin_allowlist(const Command& command) {
  Response error;
  const auto resource = require_resource_path(command, &error);
  if (resource.empty()) {
    return error;
  }
  const auto allowlist_file = plugin_allowlist_path(resource);
  const auto inbox = plugin_inbox_dir(resource);
  std::error_code ec;
  std::filesystem::create_directories(inbox, ec);
  nlohmann::json result = {
      {"allowlistPath", allowlist_file.string()},
      {"inboxDir", inbox.string()},
      {"exists", std::filesystem::exists(allowlist_file)},
      {"plugins", nlohmann::json::array()},
  };
  if (!std::filesystem::exists(allowlist_file)) {
    result["message"] = "Allowlist is missing. Copy config/plugin-allowlist.example.json to allowlistPath.";
    return make_ok(command.request_id, std::move(result));
  }
  PluginAllowlist list;
  std::string parse_error;
  if (!load_plugin_allowlist(allowlist_file, &list, &parse_error)) {
    return make_error(command.request_id, kErrorValidation, parse_error);
  }
  for (const auto& entry : list.entries) {
    const auto inbox_file = inbox / entry.file_name;
    const auto dest = plugin_dest_dir(resource, entry.kind) / entry.file_name;
    result["plugins"].push_back(allowlist_entry_status_json(
        entry, std::filesystem::exists(inbox_file), std::filesystem::exists(dest),
        plugin_visible_in_registry(entry)));
  }
  return make_ok(command.request_id, std::move(result));
}

Response handle_install_plugin(const Command& command) {
  const InstallPluginParams& params = command.install_plugin;
  std::string source = params.source;
  for (char& c : source) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (source == "reapack") {
    return make_error(command.request_id, kErrorCapabilityGap,
                      "CAPABILITY_GAP: ReaPack has no install-by-package-id API. Pin a .jsfx/.vst3/.dll on the allowlist.");
  }

  Response error;
  const auto resource = require_resource_path(command, &error);
  if (resource.empty()) {
    return error;
  }
  const auto allowlist_file = plugin_allowlist_path(resource);
  const auto inbox = plugin_inbox_dir(resource);
  std::error_code ec;
  std::filesystem::create_directories(inbox, ec);

  PluginAllowlist list;
  std::string parse_error;
  if (!std::filesystem::exists(allowlist_file)) {
    return make_error(command.request_id, kErrorFileNotFound,
                      "Allowlist is missing at " + allowlist_file.string() + ".");
  }
  if (!load_plugin_allowlist(allowlist_file, &list, &parse_error)) {
    return make_error(command.request_id, kErrorValidation, parse_error);
  }
  const PluginAllowlistEntry* entry = find_allowlist_entry(list, params.id, params.file_name);
  if (!entry) {
    return make_error(command.request_id, kErrorPluginNotFound,
                      "Plugin is not on the Windows allowlist. Add id/fileName/url/sha256; this OS does not search the web.");
  }
  if (entry->source == "reapack") {
    return make_error(command.request_id, kErrorCapabilityGap,
                      "CAPABILITY_GAP: ReaPack has no install-by-package-id API.");
  }

  const auto inbox_file = inbox / entry->file_name;
  const auto dest = plugin_dest_dir(resource, entry->kind) / entry->file_name;
  const bool inbox_present = std::filesystem::exists(inbox_file);
  const bool can_download = !entry->url.empty();
  nlohmann::json result = {
      {"id", entry->id},
      {"fileName", entry->file_name},
      {"kind", entry->kind},
      {"inboxPath", inbox_file.string()},
      {"destPath", dest.string()},
      {"dryRun", params.dry_run},
      {"wouldDownload", !inbox_present && can_download},
      {"undoable", false},
  };
  if (params.dry_run) {
    result["installed"] = std::filesystem::exists(dest);
    result["visible"] = plugin_visible_in_registry(*entry);
    return make_ok(command.request_id, std::move(result));
  }

  if (!inbox_present) {
    if (!can_download) {
      return make_error(command.request_id, kErrorFileNotFound,
                        "Inbox file is missing and the allowlist has no pinned https url+sha256 for " +
                            entry->id + ".");
    }
    std::string download_error;
    if (!download_https_file(entry->url, inbox_file, kMaxPluginDownloadBytes, &download_error)) {
      return make_error(command.request_id, kErrorCapabilityGap,
                        std::string("CAPABILITY_GAP: pinned download failed: ") + download_error);
    }
    result["downloaded"] = true;
  } else {
    result["downloaded"] = false;
  }

  if (!entry->sha256.empty()) {
    std::string hash_error;
    const std::string got = sha256_hex_file(inbox_file, &hash_error);
    if (got.empty()) {
      return make_error(command.request_id, kErrorValidation, hash_error);
    }
    if (!sha256_hex_equal(got, entry->sha256)) {
      return make_error(command.request_id, kErrorValidation,
                        "sha256 mismatch for " + entry->file_name + ".");
    }
    result["sha256"] = got;
  }

  std::string copy_error;
  if (!copy_plugin_file(inbox_file, dest, &copy_error)) {
    return make_error(command.request_id, kErrorReaperApi, copy_error);
  }
  result["copied"] = true;

  bool path_changed = false;
  if (entry->kind != "jsfx") {
    std::string path_error;
    ensure_vst_search_path(resource, plugin_dest_dir(resource, entry->kind), &path_changed, &path_error);
    result["vstPathUpdated"] = path_changed;
    if (!path_error.empty()) {
      result["vstPathNote"] = path_error;
    }
  }
  refresh_plugin_registry(&result);
  result["visible"] = plugin_visible_in_registry(*entry);
  result["installed"] = true;
  result["needsRestart"] = !result["visible"].get<bool>() && entry->kind != "jsfx";
  if (!result["visible"].get<bool>() && entry->kind == "jsfx") {
    result["needsRestart"] = true;
    result["message"] = "Copied JSFX; it is not yet visible in EnumInstalledFX. Restart REAPER if insert_fx cannot find it.";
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
    case CommandType::AnalyzeMix:
      return handle_analyze_mix(command);
    case CommandType::CompareMix:
      return handle_compare_mix(command);
    case CommandType::ApplyMaster:
      return handle_apply_master(command);
    case CommandType::ValidateDspGraph:
      return handle_validate_dsp_graph(command);
    case CommandType::InsertGeneratedFx:
      return handle_insert_generated_fx(command);
    case CommandType::SetEffectMacro:
      return handle_set_effect_macro(command);
    case CommandType::GetPluginAllowlist:
      return handle_get_plugin_allowlist(command);
    case CommandType::InstallPlugin:
      return handle_install_plugin(command);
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
