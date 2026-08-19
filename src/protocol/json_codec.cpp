#include "protocol/json_codec.h"

#include <cctype>
#include <cmath>
#include <limits>
#include <optional>
#include <nlohmann/json.hpp>

namespace rpos {

using nlohmann::json;

namespace {

std::optional<int> json_int(const json& value) {
  if (value.is_number_integer()) {
    return value.get<int>();
  }
  if (!value.is_number()) {
    return std::nullopt;
  }
  const double number = value.get<double>();
  if (!std::isfinite(number) || number != std::floor(number) ||
      number < static_cast<double>(std::numeric_limits<int>::min()) ||
      number > static_cast<double>(std::numeric_limits<int>::max())) {
    return std::nullopt;
  }
  return static_cast<int>(number);
}

std::optional<int> json_int_field(const json& object, const char* key) {
  if (!object.contains(key)) {
    return std::nullopt;
  }
  return json_int(object[key]);
}

void parse_time_spec(const json& params, TimeSpec& spec) {
  if (params.contains("startSeconds") && params["startSeconds"].is_number()) {
    spec.start_seconds = params["startSeconds"].get<double>();
  }
  if (params.contains("lengthSeconds") && params["lengthSeconds"].is_number()) {
    spec.length_seconds = params["lengthSeconds"].get<double>();
  }
  if (params.contains("lengthBeats") && params["lengthBeats"].is_number()) {
    spec.length_beats = params["lengthBeats"].get<double>();
  }
  if (params.contains("lengthQn") && params["lengthQn"].is_number()) {
    spec.length_qn = params["lengthQn"].get<double>();
  }
  if (params.contains("lengthBars") && params["lengthBars"].is_number()) {
    spec.length_bars = params["lengthBars"].get<double>();
  }
  if (params.contains("start") && params["start"].is_object()) {
    const json& start = params["start"];
    spec.start.bar = json_int_field(start, "bar");
    spec.start.beat = json_int_field(start, "beat");
    spec.start.tick = json_int_field(start, "tick");
  }
}

void parse_fx_slot(const json& params, FxSlotParams& slot) {
  if (params.contains("trackId") && params["trackId"].is_string()) {
    slot.track_id = params["trackId"].get<std::string>();
  }
  if (params.contains("fxId") && params["fxId"].is_string()) {
    slot.fx_id = params["fxId"].get<std::string>();
  }
  slot.index = json_int_field(params, "index");
}

std::string json_lower(std::string value) {
  for (char& c : value) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return value;
}

void parse_mix_target(const json& params, MixTargetParams& target) {
  if (params.contains("scope") && params["scope"].is_string()) {
    target.scope = json_lower(params["scope"].get<std::string>());
  }
  if (params.contains("sectionId") && params["sectionId"].is_string()) {
    target.section_id = params["sectionId"].get<std::string>();
  }
  if (params.contains("sectionType") && params["sectionType"].is_string()) {
    target.section_type = params["sectionType"].get<std::string>();
  }
  target.occurrence = json_int_field(params, "occurrence");
  parse_time_spec(params, target.time);
  if (params.contains("endSeconds") && params["endSeconds"].is_number()) {
    target.end_seconds = params["endSeconds"].get<double>();
  }
}

}  // namespace

DecodeResult parse_command_object(const std::string& request_id, const json& command_json) {
  if (!command_json.is_object()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "command must be an object.")};
  }
  if (!command_json.contains("type") || !command_json["type"].is_string()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "command.type must be a string.")};
  }

  const std::string type = command_json["type"].get<std::string>();
  const auto parsed_type = command_type_from_name(type);
  if (!parsed_type) {
    return DecodeResult{
        false, {}, make_error(request_id, kErrorUnknownCommand, "Unknown command type: " + type + ".")};
  }

  json params = json::object();
  if (command_json.contains("parameters")) {
    if (!command_json["parameters"].is_object()) {
      return DecodeResult{
          false, {}, make_error(request_id, kErrorInvalidRequest, "command.parameters must be an object.")};
    }
    params = command_json["parameters"];
  }

  Command command;
  command.request_id = request_id;
  command.type = *parsed_type;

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
      if (params.contains("startSeconds") && params["startSeconds"].is_number()) {
        command.play.start_seconds = params["startSeconds"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateTrack:
      if (params.contains("name") && params["name"].is_string()) {
        command.create_track.name = params["name"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::RenameTrack:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.rename_track.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("name") && params["name"].is_string()) {
        command.rename_track.name = params["name"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteTrack:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.delete_track.track_id = params["trackId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::SetTrackVolume:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.set_track_volume.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("volume") && params["volume"].is_number()) {
        command.set_track_volume.volume = params["volume"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::SetTrackPan:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.set_track_pan.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("pan") && params["pan"].is_number()) {
        command.set_track_pan.pan = params["pan"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateMarker:
      if (params.contains("name") && params["name"].is_string()) {
        command.create_marker.name = params["name"].get<std::string>();
      }
      if (params.contains("positionSeconds") && params["positionSeconds"].is_number()) {
        command.create_marker.position_seconds = params["positionSeconds"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteMarker:
      if (params.contains("markerId") && params["markerId"].is_string()) {
        command.delete_marker.marker_id = params["markerId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateRegion:
      if (params.contains("name") && params["name"].is_string()) {
        command.create_region.name = params["name"].get<std::string>();
      }
      if (params.contains("startSeconds") && params["startSeconds"].is_number()) {
        command.create_region.start_seconds = params["startSeconds"].get<double>();
      }
      if (params.contains("endSeconds") && params["endSeconds"].is_number()) {
        command.create_region.end_seconds = params["endSeconds"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteRegion:
      if (params.contains("regionId") && params["regionId"].is_string()) {
        command.delete_region.region_id = params["regionId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateMidiItem:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.create_midi_item.track_id = params["trackId"].get<std::string>();
      }
      parse_time_spec(params, command.create_midi_item.time);
      return DecodeResult{true, command, {}};
    case CommandType::InsertMidiNote:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.insert_midi_note.item_id = params["itemId"].get<std::string>();
      }
      command.insert_midi_note.pitch = json_int_field(params, "pitch");
      command.insert_midi_note.velocity = json_int_field(params, "velocity");
      command.insert_midi_note.channel = json_int_field(params, "channel");
      parse_time_spec(params, command.insert_midi_note.time);
      return DecodeResult{true, command, {}};
    case CommandType::GetMidiNotes:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.get_midi_notes.item_id = params["itemId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::DeleteMidiNote:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.delete_midi_note.item_id = params["itemId"].get<std::string>();
      }
      if (params.contains("noteId") && params["noteId"].is_string()) {
        command.delete_midi_note.note_id = params["noteId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::MoveMidiNote:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.move_midi_note.item_id = params["itemId"].get<std::string>();
      }
      if (params.contains("noteId") && params["noteId"].is_string()) {
        command.move_midi_note.note_id = params["noteId"].get<std::string>();
      }
      parse_time_spec(params, command.move_midi_note.time);
      return DecodeResult{true, command, {}};
    case CommandType::SetMidiVelocity:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.set_midi_velocity.item_id = params["itemId"].get<std::string>();
      }
      if (params.contains("noteId") && params["noteId"].is_string()) {
        command.set_midi_velocity.note_id = params["noteId"].get<std::string>();
      }
      command.set_midi_velocity.velocity = json_int_field(params, "velocity");
      return DecodeResult{true, command, {}};
    case CommandType::CreateSection:
      if (params.contains("name") && params["name"].is_string()) {
        command.create_section.name = params["name"].get<std::string>();
      }
      if (params.contains("type") && params["type"].is_string()) {
        command.create_section.section_type = params["type"].get<std::string>();
      }
      parse_time_spec(params, command.create_section.time);
      return DecodeResult{true, command, {}};
    case CommandType::UpdateSection:
      if (params.contains("sectionId") && params["sectionId"].is_string()) {
        command.update_section.section_id = params["sectionId"].get<std::string>();
      }
      if (params.contains("name") && params["name"].is_string()) {
        command.update_section.name = params["name"].get<std::string>();
      }
      if (params.contains("type") && params["type"].is_string()) {
        command.update_section.section_type = params["type"].get<std::string>();
      }
      parse_time_spec(params, command.update_section.time);
      return DecodeResult{true, command, {}};
    case CommandType::DeleteSection:
      if (params.contains("sectionId") && params["sectionId"].is_string()) {
        command.delete_section.section_id = params["sectionId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::ExecuteTransaction:
      if (params.contains("instruction") && params["instruction"].is_string()) {
        command.execute_transaction.instruction = params["instruction"].get<std::string>();
      }
      if (params.contains("commands") && params["commands"].is_array()) {
        for (const json& nested : params["commands"]) {
          command.execute_transaction.commands.push_back(nested);
        }
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateChordProgression:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.create_chord_progression.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("trackName") && params["trackName"].is_string()) {
        command.create_chord_progression.track_name = params["trackName"].get<std::string>();
      }
      if (params.contains("key") && params["key"].is_string()) {
        command.create_chord_progression.key = params["key"].get<std::string>();
      }
      if (params.contains("mode") && params["mode"].is_string()) {
        command.create_chord_progression.mode = params["mode"].get<std::string>();
      }
      if (params.contains("progression") && params["progression"].is_array()) {
        for (const json& item : params["progression"]) {
          if (item.is_string()) {
            command.create_chord_progression.progression.push_back(item.get<std::string>());
          }
        }
      }
      if (params.contains("bars") && params["bars"].is_number()) {
        command.create_chord_progression.bars = params["bars"].get<double>();
      }
      command.create_chord_progression.octave = json_int_field(params, "octave");
      if (params.contains("voicing") && params["voicing"].is_string()) {
        command.create_chord_progression.voicing = params["voicing"].get<std::string>();
      }
      command.create_chord_progression.inversion = json_int_field(params, "inversion");
      if (params.contains("voiceLeading") && params["voiceLeading"].is_boolean()) {
        command.create_chord_progression.voice_leading = params["voiceLeading"].get<bool>();
      }
      if (params.contains("includeBass") && params["includeBass"].is_boolean()) {
        command.create_chord_progression.include_bass = params["includeBass"].get<bool>();
      }
      command.create_chord_progression.velocity = json_int_field(params, "velocity");
      command.create_chord_progression.channel = json_int_field(params, "channel");
      parse_time_spec(params, command.create_chord_progression.time);
      return DecodeResult{true, command, {}};
    case CommandType::SetTempo:
      if (params.contains("bpm") && params["bpm"].is_number()) {
        command.set_tempo.bpm = params["bpm"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::AnalyzeSource:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.analyze_source.item_id = params["itemId"].get<std::string>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.analyze_source.track_id = params["trackId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::SelectItem:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.select_item.item_id = params["itemId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateAudioItem:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.create_audio_item.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("path") && params["path"].is_string()) {
        command.create_audio_item.path = params["path"].get<std::string>();
      }
      if (params.contains("startSeconds") && params["startSeconds"].is_number()) {
        command.create_audio_item.start_seconds = params["startSeconds"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateAccompaniment:
      if (params.contains("itemId") && params["itemId"].is_string()) {
        command.create_accompaniment.item_id = params["itemId"].get<std::string>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.create_accompaniment.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("roles") && params["roles"].is_array()) {
        for (const json& item : params["roles"]) {
          if (item.is_string()) {
            command.create_accompaniment.roles.push_back(item.get<std::string>());
          }
        }
      }
      if (params.contains("density") && params["density"].is_number()) {
        command.create_accompaniment.density = params["density"].get<double>();
      }
      if (params.contains("trackName") && params["trackName"].is_string()) {
        command.create_accompaniment.track_name = params["trackName"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::CreateMidiPart:
      if (params.contains("role") && params["role"].is_string()) {
        command.create_midi_part.role = params["role"].get<std::string>();
      }
      if (params.contains("style") && params["style"].is_string()) {
        command.create_midi_part.style = params["style"].get<std::string>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.create_midi_part.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("trackName") && params["trackName"].is_string()) {
        command.create_midi_part.track_name = params["trackName"].get<std::string>();
      }
      if (params.contains("key") && params["key"].is_string()) {
        command.create_midi_part.key = params["key"].get<std::string>();
      }
      if (params.contains("mode") && params["mode"].is_string()) {
        command.create_midi_part.mode = params["mode"].get<std::string>();
      }
      if (params.contains("progression") && params["progression"].is_array()) {
        for (const json& item : params["progression"]) {
          if (item.is_string()) {
            command.create_midi_part.progression.push_back(item.get<std::string>());
          }
        }
      }
      if (params.contains("bars") && params["bars"].is_number()) {
        command.create_midi_part.bars = params["bars"].get<double>();
      }
      command.create_midi_part.octave = json_int_field(params, "octave");
      if (params.contains("density") && params["density"].is_number()) {
        command.create_midi_part.density = params["density"].get<double>();
      }
      parse_time_spec(params, command.create_midi_part.time);
      return DecodeResult{true, command, {}};
    case CommandType::TransformSection:
      if (params.contains("transform") && params["transform"].is_string()) {
        command.transform_section.transform = params["transform"].get<std::string>();
      }
      if (params.contains("sectionId") && params["sectionId"].is_string()) {
        command.transform_section.section_id = params["sectionId"].get<std::string>();
      }
      if (params.contains("sectionType") && params["sectionType"].is_string()) {
        command.transform_section.section_type = params["sectionType"].get<std::string>();
      }
      command.transform_section.occurrence = json_int_field(params, "occurrence");
      if (params.contains("amount") && params["amount"].is_number()) {
        command.transform_section.amount = params["amount"].get<double>();
      }
      if (params.contains("layerRole") && params["layerRole"].is_string()) {
        command.transform_section.layer_role = params["layerRole"].get<std::string>();
      } else if (params.contains("role") && params["role"].is_string()) {
        command.transform_section.layer_role = params["role"].get<std::string>();
      }
      if (params.contains("bars") && params["bars"].is_number()) {
        command.transform_section.bars = params["bars"].get<double>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.transform_section.track_id = params["trackId"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::ApplySound:
      if (params.contains("intent") && params["intent"].is_string()) {
        command.apply_sound.intent = params["intent"].get<std::string>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.apply_sound.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("target") && params["target"].is_string()) {
        command.apply_sound.target = params["target"].get<std::string>();
      }
      if (params.contains("sourceTrackId") && params["sourceTrackId"].is_string()) {
        command.apply_sound.source_track_id = params["sourceTrackId"].get<std::string>();
      }
      if (params.contains("source") && params["source"].is_string()) {
        command.apply_sound.source = params["source"].get<std::string>();
      }
      if (params.contains("amount") && params["amount"].is_number()) {
        command.apply_sound.amount = params["amount"].get<double>();
      }
      if (params.contains("plugin") && params["plugin"].is_string()) {
        command.apply_sound.plugin = params["plugin"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::ApplyMix:
      if (params.contains("intent") && params["intent"].is_string()) {
        command.apply_mix.intent = params["intent"].get<std::string>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.apply_mix.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("target") && params["target"].is_string()) {
        command.apply_mix.target = params["target"].get<std::string>();
      }
      if (params.contains("otherTrackId") && params["otherTrackId"].is_string()) {
        command.apply_mix.other_track_id = params["otherTrackId"].get<std::string>();
      }
      if (params.contains("other") && params["other"].is_string()) {
        command.apply_mix.other = params["other"].get<std::string>();
      }
      if (params.contains("destTrackId") && params["destTrackId"].is_string()) {
        command.apply_mix.dest_track_id = params["destTrackId"].get<std::string>();
      }
      if (params.contains("destName") && params["destName"].is_string()) {
        command.apply_mix.dest_name = params["destName"].get<std::string>();
      }
      if (params.contains("amount") && params["amount"].is_number()) {
        command.apply_mix.amount = params["amount"].get<double>();
      }
      if (params.contains("pan") && params["pan"].is_number()) {
        command.apply_mix.pan = params["pan"].get<double>();
      }
      if (params.contains("gainDb") && params["gainDb"].is_number()) {
        command.apply_mix.gain_db = params["gainDb"].get<double>();
      }
      if (params.contains("band") && params["band"].is_string()) {
        command.apply_mix.band = params["band"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::GetInstalledPlugins:
      if (params.contains("query") && params["query"].is_string()) {
        command.get_installed_plugins.query = params["query"].get<std::string>();
      }
      command.get_installed_plugins.limit = json_int_field(params, "limit");
      return DecodeResult{true, command, {}};
    case CommandType::GetFxChain:
    case CommandType::GetFxParameters:
    case CommandType::RemoveFx:
    case CommandType::EnableFx:
    case CommandType::DisableFx:
      parse_fx_slot(params, command.fx_slot);
      return DecodeResult{true, command, {}};
    case CommandType::InsertFx:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.insert_fx.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("name") && params["name"].is_string()) {
        command.insert_fx.name = params["name"].get<std::string>();
      }
      if (params.contains("pluginId") && params["pluginId"].is_string()) {
        command.insert_fx.plugin_id = params["pluginId"].get<std::string>();
      }
      if (params.contains("ident") && params["ident"].is_string()) {
        command.insert_fx.ident = params["ident"].get<std::string>();
      }
      command.insert_fx.index = json_int_field(params, "index");
      return DecodeResult{true, command, {}};
    case CommandType::SetFxParameter:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.set_fx_parameter.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("fxId") && params["fxId"].is_string()) {
        command.set_fx_parameter.fx_id = params["fxId"].get<std::string>();
      }
      command.set_fx_parameter.index = json_int_field(params, "index");
      command.set_fx_parameter.param_index = json_int_field(params, "paramIndex");
      if (params.contains("paramName") && params["paramName"].is_string()) {
        command.set_fx_parameter.param_name = params["paramName"].get<std::string>();
      }
      if (params.contains("value") && params["value"].is_number()) {
        command.set_fx_parameter.value = params["value"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::GetAutomation:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.get_automation.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("fxId") && params["fxId"].is_string()) {
        command.get_automation.fx_id = params["fxId"].get<std::string>();
      }
      command.get_automation.index = json_int_field(params, "index");
      command.get_automation.param_index = json_int_field(params, "paramIndex");
      if (params.contains("paramName") && params["paramName"].is_string()) {
        command.get_automation.param_name = params["paramName"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::AddAutomationPoint:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.add_automation_point.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("fxId") && params["fxId"].is_string()) {
        command.add_automation_point.fx_id = params["fxId"].get<std::string>();
      }
      command.add_automation_point.index = json_int_field(params, "index");
      command.add_automation_point.param_index = json_int_field(params, "paramIndex");
      if (params.contains("paramName") && params["paramName"].is_string()) {
        command.add_automation_point.param_name = params["paramName"].get<std::string>();
      }
      parse_time_spec(params, command.add_automation_point.time);
      if (params.contains("value") && params["value"].is_number()) {
        command.add_automation_point.value = params["value"].get<double>();
      }
      if (params.contains("shape") && params["shape"].is_string()) {
        command.add_automation_point.shape = params["shape"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::ApplyEffectAutomation:
      if (params.contains("intent") && params["intent"].is_string()) {
        command.apply_effect_automation.intent = params["intent"].get<std::string>();
      }
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.apply_effect_automation.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("target") && params["target"].is_string()) {
        command.apply_effect_automation.target = params["target"].get<std::string>();
      }
      if (params.contains("sectionId") && params["sectionId"].is_string()) {
        command.apply_effect_automation.section_id = params["sectionId"].get<std::string>();
      }
      if (params.contains("sectionType") && params["sectionType"].is_string()) {
        command.apply_effect_automation.section_type = params["sectionType"].get<std::string>();
      }
      command.apply_effect_automation.occurrence = json_int_field(params, "occurrence");
      parse_time_spec(params, command.apply_effect_automation.time);
      if (params.contains("amount") && params["amount"].is_number()) {
        command.apply_effect_automation.amount = params["amount"].get<double>();
      }
      if (params.contains("bars") && params["bars"].is_number()) {
        command.apply_effect_automation.bars = params["bars"].get<double>();
      }
      if (params.contains("plugin") && params["plugin"].is_string()) {
        command.apply_effect_automation.plugin = params["plugin"].get<std::string>();
      }
      if (params.contains("fxId") && params["fxId"].is_string()) {
        command.apply_effect_automation.fx_id = params["fxId"].get<std::string>();
      }
      if (params.contains("policy") && params["policy"].is_string()) {
        command.apply_effect_automation.policy = params["policy"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::GetProjectSnapshot:
      if (params.contains("attachAnalysis") && params["attachAnalysis"].is_boolean()) {
        command.get_project_snapshot.attach_analysis = params["attachAnalysis"].get<bool>();
      }
      command.get_project_snapshot.plugin_limit = json_int_field(params, "pluginLimit");
      return DecodeResult{true, command, {}};
    case CommandType::GetSectionContext:
      if (params.contains("sectionId") && params["sectionId"].is_string()) {
        command.get_section_context.section_id = params["sectionId"].get<std::string>();
      }
      if (params.contains("sectionType") && params["sectionType"].is_string()) {
        command.get_section_context.section_type = params["sectionType"].get<std::string>();
      }
      command.get_section_context.occurrence = json_int_field(params, "occurrence");
      return DecodeResult{true, command, {}};
    case CommandType::RunReaScript:
      if (params.contains("script") && params["script"].is_string()) {
        command.run_reascript.script = params["script"].get<std::string>();
      }
      if (params.contains("jobText") && params["jobText"].is_string()) {
        command.run_reascript.job_text = params["jobText"].get<std::string>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::AnalyzeMix:
      parse_mix_target(params, command.analyze_mix.target);
      return DecodeResult{true, command, {}};
    case CommandType::CompareMix:
      if (params.contains("a") && params["a"].is_object()) {
        parse_mix_target(params["a"], command.compare_mix.a);
        command.compare_mix.has_a = true;
      }
      if (params.contains("b") && params["b"].is_object()) {
        parse_mix_target(params["b"], command.compare_mix.b);
        command.compare_mix.has_b = true;
      }
      if (params.contains("intent") && params["intent"].is_string()) {
        command.compare_mix.intent = json_lower(params["intent"].get<std::string>());
      }
      return DecodeResult{true, command, {}};
    case CommandType::ApplyMaster:
      parse_mix_target(params, command.apply_master.target);
      if (params.contains("intent") && params["intent"].is_string()) {
        command.apply_master.intent = json_lower(params["intent"].get<std::string>());
      }
      if (params.contains("keepDynamic") && params["keepDynamic"].is_boolean()) {
        command.apply_master.keep_dynamic = params["keepDynamic"].get<bool>();
      }
      if (params.contains("dryRun") && params["dryRun"].is_boolean()) {
        command.apply_master.dry_run = params["dryRun"].get<bool>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::ValidateDspGraph:
      if (params.contains("graph") && params["graph"].is_object()) {
        command.validate_dsp_graph.graph = params["graph"];
      } else if (params.contains("nodes")) {
        command.validate_dsp_graph.graph = params;
      }
      return DecodeResult{true, command, {}};
    case CommandType::InsertGeneratedFx:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.insert_generated_fx.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("sourceTrackId") && params["sourceTrackId"].is_string()) {
        command.insert_generated_fx.source_track_id = params["sourceTrackId"].get<std::string>();
      }
      if (params.contains("intent") && params["intent"].is_string()) {
        command.insert_generated_fx.intent = json_lower(params["intent"].get<std::string>());
      }
      command.insert_generated_fx.index = json_int_field(params, "index");
      if (params.contains("graph") && params["graph"].is_object()) {
        command.insert_generated_fx.graph = params["graph"];
      }
      return DecodeResult{true, command, {}};
    case CommandType::SetEffectMacro:
      if (params.contains("trackId") && params["trackId"].is_string()) {
        command.set_effect_macro.track_id = params["trackId"].get<std::string>();
      }
      if (params.contains("fxId") && params["fxId"].is_string()) {
        command.set_effect_macro.fx_id = params["fxId"].get<std::string>();
      }
      command.set_effect_macro.index = json_int_field(params, "index");
      if (params.contains("macro") && params["macro"].is_string()) {
        command.set_effect_macro.macro = params["macro"].get<std::string>();
      }
      if (params.contains("value") && params["value"].is_number()) {
        command.set_effect_macro.value = params["value"].get<double>();
      }
      if (params.contains("delta") && params["delta"].is_number()) {
        command.set_effect_macro.delta = params["delta"].get<double>();
      }
      if (params.contains("amount") && params["amount"].is_number()) {
        command.set_effect_macro.amount = params["amount"].get<double>();
      }
      return DecodeResult{true, command, {}};
    case CommandType::GetPluginAllowlist:
      return DecodeResult{true, command, {}};
    case CommandType::InstallPlugin:
      if (params.contains("id") && params["id"].is_string()) {
        command.install_plugin.id = params["id"].get<std::string>();
      }
      if (params.contains("fileName") && params["fileName"].is_string()) {
        command.install_plugin.file_name = params["fileName"].get<std::string>();
      } else if (params.contains("file_name") && params["file_name"].is_string()) {
        command.install_plugin.file_name = params["file_name"].get<std::string>();
      }
      if (params.contains("source") && params["source"].is_string()) {
        command.install_plugin.source = params["source"].get<std::string>();
      }
      if (params.contains("url") && params["url"].is_string()) {
        command.install_plugin.url = params["url"].get<std::string>();
      }
      if (params.contains("query") && params["query"].is_string()) {
        command.install_plugin.query = params["query"].get<std::string>();
      }
      if (params.contains("search") && params["search"].is_string() && command.install_plugin.query.empty()) {
        command.install_plugin.query = params["search"].get<std::string>();
      }
      if (params.contains("dryRun") && params["dryRun"].is_boolean()) {
        command.install_plugin.dry_run = params["dryRun"].get<bool>();
      }
      return DecodeResult{true, command, {}};
  }

  return DecodeResult{
      false, {}, make_error(request_id, kErrorUnknownCommand, "Unknown command type: " + type + ".")};
}

DecodeResult parse_request_line(const std::string& raw_line) {
  std::string line = raw_line;
  if (!line.empty() && line.back() == '\r') {
    line.pop_back();
  }

  json j = json::parse(line, nullptr, false);
  if (j.is_discarded() || !j.is_object()) {
    return DecodeResult{false, {}, make_error("", kErrorInvalidJson, "Request is not a JSON object.")};
  }

  std::string request_id;
  if (j.contains("requestId") && j["requestId"].is_string()) {
    request_id = j["requestId"].get<std::string>();
  }
  if (request_id.empty()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "requestId must be a non-empty string.")};
  }

  if (!j.contains("command") || !j["command"].is_object()) {
    return DecodeResult{false, {}, make_error(request_id, kErrorInvalidRequest, "command must be an object.")};
  }

  return parse_command_object(request_id, j["command"]);
}

std::string serialize_response(const Response& response) {
  json j;
  j["requestId"] = response.request_id;
  j["success"] = response.success;
  if (response.success) {
    j["result"] = response.result;
  } else if (response.error) {
    j["error"] = json{
        {"code", response.error->code},
        {"message", response.error->message},
    };
  }
  return j.dump() + "\n";
}

}  // namespace rpos
