#include "commands/types.h"

namespace rpos {

const char* command_type_name(CommandType type) {
  switch (type) {
    case CommandType::Ping:
      return "ping";
    case CommandType::CreateTrack:
      return "create_track";
    case CommandType::GetProjectState:
      return "get_project_state";
    case CommandType::Undo:
      return "undo";
    case CommandType::Redo:
      return "redo";
    case CommandType::RenameTrack:
      return "rename_track";
    case CommandType::DeleteTrack:
      return "delete_track";
    case CommandType::SetTrackVolume:
      return "set_track_volume";
    case CommandType::SetTrackPan:
      return "set_track_pan";
    case CommandType::Play:
      return "play";
    case CommandType::Stop:
      return "stop";
    case CommandType::CreateMarker:
      return "create_marker";
    case CommandType::DeleteMarker:
      return "delete_marker";
    case CommandType::CreateRegion:
      return "create_region";
    case CommandType::DeleteRegion:
      return "delete_region";
    case CommandType::CreateMidiItem:
      return "create_midi_item";
    case CommandType::InsertMidiNote:
      return "insert_midi_note";
    case CommandType::GetMidiNotes:
      return "get_midi_notes";
    case CommandType::DeleteMidiNote:
      return "delete_midi_note";
    case CommandType::MoveMidiNote:
      return "move_midi_note";
    case CommandType::SetMidiVelocity:
      return "set_midi_velocity";
    case CommandType::CreateSection:
      return "create_section";
    case CommandType::UpdateSection:
      return "update_section";
    case CommandType::DeleteSection:
      return "delete_section";
    case CommandType::ExecuteTransaction:
      return "execute_transaction";
    case CommandType::GetHistory:
      return "get_history";
    case CommandType::CreateChordProgression:
      return "create_chord_progression";
    case CommandType::SetTempo:
      return "set_tempo";
    case CommandType::AnalyzeSource:
      return "analyze_source";
    case CommandType::SelectItem:
      return "select_item";
    case CommandType::CreateAudioItem:
      return "create_audio_item";
    case CommandType::CreateAccompaniment:
      return "create_accompaniment";
    case CommandType::CreateMidiPart:
      return "create_midi_part";
    case CommandType::TransformSection:
      return "transform_section";
    case CommandType::ApplyMix:
      return "apply_mix";
    case CommandType::GetInstalledPlugins:
      return "get_installed_plugins";
    case CommandType::GetFxChain:
      return "get_fx_chain";
    case CommandType::GetFxParameters:
      return "get_fx_parameters";
    case CommandType::InsertFx:
      return "insert_fx";
    case CommandType::RemoveFx:
      return "remove_fx";
    case CommandType::EnableFx:
      return "enable_fx";
    case CommandType::DisableFx:
      return "disable_fx";
    case CommandType::SetFxParameter:
      return "set_fx_parameter";
    case CommandType::ApplySound:
      return "apply_sound";
    case CommandType::GetAutomation:
      return "get_automation";
    case CommandType::AddAutomationPoint:
      return "add_automation_point";
    case CommandType::ApplyEffectAutomation:
      return "apply_effect_automation";
    case CommandType::GetProjectSnapshot:
      return "get_project_snapshot";
    case CommandType::GetSelectedContext:
      return "get_selected_context";
    case CommandType::GetSectionContext:
      return "get_section_context";
    case CommandType::RunReaScript:
      return "run_reascript";
    case CommandType::AnalyzeMix:
      return "analyze_mix";
    case CommandType::CompareMix:
      return "compare_mix";
    case CommandType::ApplyMaster:
      return "apply_master";
    case CommandType::ValidateDspGraph:
      return "validate_dsp_graph";
    case CommandType::InsertGeneratedFx:
      return "insert_generated_fx";
    case CommandType::SetEffectMacro:
      return "set_effect_macro";
    case CommandType::GetPluginAllowlist:
      return "get_plugin_allowlist";
    case CommandType::InstallPlugin:
      return "install_plugin";
  }
  return "unknown";
}

std::optional<CommandType> command_type_from_name(const std::string& name) {
  if (name == "ping") {
    return CommandType::Ping;
  }
  if (name == "create_track") {
    return CommandType::CreateTrack;
  }
  if (name == "get_project_state") {
    return CommandType::GetProjectState;
  }
  if (name == "undo") {
    return CommandType::Undo;
  }
  if (name == "redo") {
    return CommandType::Redo;
  }
  if (name == "rename_track") {
    return CommandType::RenameTrack;
  }
  if (name == "delete_track") {
    return CommandType::DeleteTrack;
  }
  if (name == "set_track_volume") {
    return CommandType::SetTrackVolume;
  }
  if (name == "set_track_pan") {
    return CommandType::SetTrackPan;
  }
  if (name == "play") {
    return CommandType::Play;
  }
  if (name == "stop") {
    return CommandType::Stop;
  }
  if (name == "create_marker") {
    return CommandType::CreateMarker;
  }
  if (name == "delete_marker") {
    return CommandType::DeleteMarker;
  }
  if (name == "create_region") {
    return CommandType::CreateRegion;
  }
  if (name == "delete_region") {
    return CommandType::DeleteRegion;
  }
  if (name == "create_midi_item") {
    return CommandType::CreateMidiItem;
  }
  if (name == "insert_midi_note") {
    return CommandType::InsertMidiNote;
  }
  if (name == "get_midi_notes") {
    return CommandType::GetMidiNotes;
  }
  if (name == "delete_midi_note") {
    return CommandType::DeleteMidiNote;
  }
  if (name == "move_midi_note") {
    return CommandType::MoveMidiNote;
  }
  if (name == "set_midi_velocity") {
    return CommandType::SetMidiVelocity;
  }
  if (name == "create_section") {
    return CommandType::CreateSection;
  }
  if (name == "update_section") {
    return CommandType::UpdateSection;
  }
  if (name == "delete_section") {
    return CommandType::DeleteSection;
  }
  if (name == "execute_transaction") {
    return CommandType::ExecuteTransaction;
  }
  if (name == "get_history") {
    return CommandType::GetHistory;
  }
  if (name == "create_chord_progression") {
    return CommandType::CreateChordProgression;
  }
  if (name == "set_tempo") {
    return CommandType::SetTempo;
  }
  if (name == "analyze_source") {
    return CommandType::AnalyzeSource;
  }
  if (name == "select_item") {
    return CommandType::SelectItem;
  }
  if (name == "create_audio_item") {
    return CommandType::CreateAudioItem;
  }
  if (name == "create_accompaniment") {
    return CommandType::CreateAccompaniment;
  }
  if (name == "create_midi_part") {
    return CommandType::CreateMidiPart;
  }
  if (name == "transform_section") {
    return CommandType::TransformSection;
  }
  if (name == "apply_mix") {
    return CommandType::ApplyMix;
  }
  if (name == "get_installed_plugins") {
    return CommandType::GetInstalledPlugins;
  }
  if (name == "get_fx_chain") {
    return CommandType::GetFxChain;
  }
  if (name == "get_fx_parameters") {
    return CommandType::GetFxParameters;
  }
  if (name == "insert_fx") {
    return CommandType::InsertFx;
  }
  if (name == "remove_fx") {
    return CommandType::RemoveFx;
  }
  if (name == "enable_fx") {
    return CommandType::EnableFx;
  }
  if (name == "disable_fx") {
    return CommandType::DisableFx;
  }
  if (name == "set_fx_parameter") {
    return CommandType::SetFxParameter;
  }
  if (name == "apply_sound") {
    return CommandType::ApplySound;
  }
  if (name == "get_automation") {
    return CommandType::GetAutomation;
  }
  if (name == "add_automation_point") {
    return CommandType::AddAutomationPoint;
  }
  if (name == "apply_effect_automation") {
    return CommandType::ApplyEffectAutomation;
  }
  if (name == "get_project_snapshot") {
    return CommandType::GetProjectSnapshot;
  }
  if (name == "get_selected_context") {
    return CommandType::GetSelectedContext;
  }
  if (name == "get_section_context") {
    return CommandType::GetSectionContext;
  }
  if (name == "run_reascript") {
    return CommandType::RunReaScript;
  }
  if (name == "analyze_mix") {
    return CommandType::AnalyzeMix;
  }
  if (name == "compare_mix") {
    return CommandType::CompareMix;
  }
  if (name == "apply_master") {
    return CommandType::ApplyMaster;
  }
  if (name == "validate_dsp_graph") {
    return CommandType::ValidateDspGraph;
  }
  if (name == "insert_generated_fx") {
    return CommandType::InsertGeneratedFx;
  }
  if (name == "set_effect_macro") {
    return CommandType::SetEffectMacro;
  }
  if (name == "get_plugin_allowlist") {
    return CommandType::GetPluginAllowlist;
  }
  if (name == "install_plugin") {
    return CommandType::InstallPlugin;
  }
  return std::nullopt;
}

bool command_forbidden_in_transaction(CommandType type) {
  return type == CommandType::ExecuteTransaction || type == CommandType::Undo ||
         type == CommandType::Redo || type == CommandType::AnalyzeMix ||
         type == CommandType::CompareMix || type == CommandType::ApplyMaster ||
         type == CommandType::InstallPlugin;
}

}  // namespace rpos
