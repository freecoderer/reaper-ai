#pragma once

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace rpos {

enum class CommandType {
  Ping,
  CreateTrack,
  GetProjectState,
  Undo,
  Redo,
  RenameTrack,
  DeleteTrack,
  SetTrackVolume,
  SetTrackPan,
  Play,
  Stop,
  CreateMarker,
  DeleteMarker,
  CreateRegion,
  DeleteRegion,
  CreateMidiItem,
  InsertMidiNote,
  GetMidiNotes,
  DeleteMidiNote,
  MoveMidiNote,
  SetMidiVelocity,
  CreateSection,
  UpdateSection,
  DeleteSection,
  ExecuteTransaction,
  GetHistory,
  CreateChordProgression,
  SetTempo,
  AnalyzeSource,
  SelectItem,
  CreateAudioItem,
  CreateAccompaniment,
  CreateMidiPart,
  TransformSection,
  ApplyMix,
  GetInstalledPlugins,
  GetFxChain,
  GetFxParameters,
  InsertFx,
  RemoveFx,
  EnableFx,
  DisableFx,
  SetFxParameter,
  ApplySound,
  GetAutomation,
  AddAutomationPoint,
  ApplyEffectAutomation,
  GetProjectSnapshot,
  GetSelectedContext,
  GetSectionContext,
  RunReaScript,
  AnalyzeMix,
  CompareMix,
  ApplyMaster,
  ValidateDspGraph,
  InsertGeneratedFx,
  SetEffectMacro,
  GetPluginAllowlist,
  InstallPlugin,
};

const char* command_type_name(CommandType type);
std::optional<CommandType> command_type_from_name(const std::string& name);
bool command_forbidden_in_transaction(CommandType type);

struct MusicalPositionFields {
  std::optional<int> bar;
  std::optional<int> beat;
  std::optional<int> tick;
};

struct TimeSpec {
  MusicalPositionFields start;
  std::optional<double> start_seconds;
  std::optional<double> length_seconds;
  std::optional<double> length_beats;
  std::optional<double> length_qn;
  std::optional<double> length_bars;
};

struct CreateTrackParams {
  std::string name;
};

struct RenameTrackParams {
  std::string track_id;
  std::string name;
};

struct DeleteTrackParams {
  std::string track_id;
};

struct SetTrackVolumeParams {
  std::string track_id;
  std::optional<double> volume;
};

struct SetTrackPanParams {
  std::string track_id;
  std::optional<double> pan;
};

struct PlayParams {
  std::optional<double> start_seconds;
};

struct CreateMarkerParams {
  std::string name;
  std::optional<double> position_seconds;
};

struct DeleteMarkerParams {
  std::string marker_id;
};

struct CreateRegionParams {
  std::string name;
  std::optional<double> start_seconds;
  std::optional<double> end_seconds;
};

struct DeleteRegionParams {
  std::string region_id;
};

struct CreateMidiItemParams {
  std::string track_id;
  TimeSpec time;
};

struct InsertMidiNoteParams {
  std::string item_id;
  std::optional<int> pitch;
  std::optional<int> velocity;
  std::optional<int> channel;
  TimeSpec time;
};

struct GetMidiNotesParams {
  std::string item_id;
};

struct DeleteMidiNoteParams {
  std::string item_id;
  std::string note_id;
};

struct MoveMidiNoteParams {
  std::string item_id;
  std::string note_id;
  TimeSpec time;
};

struct SetMidiVelocityParams {
  std::string item_id;
  std::string note_id;
  std::optional<int> velocity;
};

struct CreateSectionParams {
  std::string name;
  std::string section_type;
  TimeSpec time;
};

struct DeleteSectionParams {
  std::string section_id;
};

struct UpdateSectionParams {
  std::string section_id;
  std::string name;
  std::string section_type;
  TimeSpec time;
};

struct ExecuteTransactionParams {
  std::string instruction;
  std::vector<nlohmann::json> commands;
};

struct SetTempoParams {
  std::optional<double> bpm;
};

struct AnalyzeSourceParams {
  std::string item_id;
  std::string track_id;
};

struct SelectItemParams {
  std::string item_id;
};

struct CreateAudioItemParams {
  std::string track_id;
  std::string path;
  std::optional<double> start_seconds;
};

struct CreateAccompanimentParams {
  std::string item_id;
  std::string track_id;
  std::vector<std::string> roles;
  std::optional<double> density;
  std::string track_name;
};

struct CreateMidiPartParams {
  std::string role;
  std::string style;
  std::string track_id;
  std::string track_name;
  std::string key;
  std::string mode;
  std::vector<std::string> progression;
  std::optional<double> bars;
  std::optional<int> octave;
  std::optional<double> density;
  TimeSpec time;
};

struct TransformSectionParams {
  std::string transform;
  std::string section_id;
  std::string section_type;
  std::optional<int> occurrence;
  std::optional<double> amount;
  std::string layer_role;
  std::optional<double> bars;
  std::string track_id;
};

struct ApplyMixParams {
  std::string intent;
  std::string track_id;
  std::string target;
  std::string other_track_id;
  std::string other;
  std::string dest_track_id;
  std::string dest_name;
  std::optional<double> amount;
  std::optional<double> pan;
  std::optional<double> gain_db;
  std::string band;
};

struct GetInstalledPluginsParams {
  std::string query;
  std::optional<int> limit;
};

struct FxSlotParams {
  std::string track_id;
  std::string fx_id;
  std::optional<int> index;
};

struct InsertFxParams {
  std::string track_id;
  std::string name;
  std::string plugin_id;
  std::string ident;
  std::optional<int> index;
};

struct SetFxParameterParams {
  std::string track_id;
  std::string fx_id;
  std::optional<int> index;
  std::optional<int> param_index;
  std::string param_name;
  std::optional<double> value;
};

struct ApplySoundParams {
  std::string intent;
  std::string track_id;
  std::string target;
  std::string source_track_id;
  std::string source;
  std::optional<double> amount;
  std::string plugin;
};

struct GetAutomationParams {
  std::string track_id;
  std::string fx_id;
  std::optional<int> index;
  std::optional<int> param_index;
  std::string param_name;
};

struct AddAutomationPointParams {
  std::string track_id;
  std::string fx_id;
  std::optional<int> index;
  std::optional<int> param_index;
  std::string param_name;
  TimeSpec time;
  std::optional<double> value;
  std::string shape;
};

struct ApplyEffectAutomationParams {
  std::string intent;
  std::string track_id;
  std::string target;
  std::string section_id;
  std::string section_type;
  std::optional<int> occurrence;
  TimeSpec time;
  std::optional<double> amount;
  std::optional<double> bars;
  std::string plugin;
  std::string fx_id;
  std::string policy;
};

struct GetProjectSnapshotParams {
  bool attach_analysis = true;
  std::optional<int> plugin_limit;
};

struct GetSectionContextParams {
  std::string section_id;
  std::string section_type;
  std::optional<int> occurrence;
};

struct RunReaScriptParams {
  std::string script;
  std::string job_text;
};

struct MixTargetParams {
  std::string scope;
  std::string section_id;
  std::string section_type;
  std::optional<int> occurrence;
  TimeSpec time;
  std::optional<double> end_seconds;
};

struct AnalyzeMixParams {
  MixTargetParams target;
};

struct CompareMixParams {
  MixTargetParams a;
  MixTargetParams b;
  std::string intent;
  bool has_a = false;
  bool has_b = false;
};

struct ApplyMasterParams {
  std::string intent;
  std::optional<bool> keep_dynamic;
  std::optional<bool> dry_run;
  MixTargetParams target;
};

struct ValidateDspGraphParams {
  nlohmann::json graph = nlohmann::json::object();
};

struct InsertGeneratedFxParams {
  std::string track_id;
  std::string source_track_id;
  nlohmann::json graph = nlohmann::json::object();
  std::string intent;
  std::optional<int> index;
};

struct SetEffectMacroParams {
  std::string track_id;
  std::string fx_id;
  std::optional<int> index;
  std::string macro;
  std::optional<double> value;
  std::optional<double> delta;
  std::optional<double> amount;
};

struct GetPluginAllowlistParams {};

struct InstallPluginParams {
  std::string id;
  std::string file_name;
  std::string source;
  std::string url;
  std::string query;
  bool dry_run = false;
};

struct CreateChordProgressionParams {
  std::string track_id;
  std::string track_name;
  std::string key;
  std::string mode;
  std::vector<std::string> progression;
  std::optional<double> bars;
  std::optional<int> octave;
  std::string voicing;
  std::optional<int> inversion;
  std::optional<bool> voice_leading;
  std::optional<bool> include_bass;
  std::optional<int> velocity;
  std::optional<int> channel;
  TimeSpec time;
};

struct Command {
  std::string request_id;
  CommandType type{};
  CreateTrackParams create_track;
  RenameTrackParams rename_track;
  DeleteTrackParams delete_track;
  SetTrackVolumeParams set_track_volume;
  SetTrackPanParams set_track_pan;
  PlayParams play;
  CreateMarkerParams create_marker;
  DeleteMarkerParams delete_marker;
  CreateRegionParams create_region;
  DeleteRegionParams delete_region;
  CreateMidiItemParams create_midi_item;
  InsertMidiNoteParams insert_midi_note;
  GetMidiNotesParams get_midi_notes;
  DeleteMidiNoteParams delete_midi_note;
  MoveMidiNoteParams move_midi_note;
  SetMidiVelocityParams set_midi_velocity;
  CreateSectionParams create_section;
  UpdateSectionParams update_section;
  DeleteSectionParams delete_section;
  ExecuteTransactionParams execute_transaction;
  CreateChordProgressionParams create_chord_progression;
  SetTempoParams set_tempo;
  AnalyzeSourceParams analyze_source;
  SelectItemParams select_item;
  CreateAudioItemParams create_audio_item;
  CreateAccompanimentParams create_accompaniment;
  CreateMidiPartParams create_midi_part;
  TransformSectionParams transform_section;
  ApplyMixParams apply_mix;
  GetInstalledPluginsParams get_installed_plugins;
  FxSlotParams fx_slot;
  InsertFxParams insert_fx;
  SetFxParameterParams set_fx_parameter;
  ApplySoundParams apply_sound;
  GetAutomationParams get_automation;
  AddAutomationPointParams add_automation_point;
  ApplyEffectAutomationParams apply_effect_automation;
  GetProjectSnapshotParams get_project_snapshot;
  GetSectionContextParams get_section_context;
  RunReaScriptParams run_reascript;
  AnalyzeMixParams analyze_mix;
  CompareMixParams compare_mix;
  ApplyMasterParams apply_master;
  ValidateDspGraphParams validate_dsp_graph;
  InsertGeneratedFxParams insert_generated_fx;
  SetEffectMacroParams set_effect_macro;
  GetPluginAllowlistParams get_plugin_allowlist;
  InstallPluginParams install_plugin;
};

}  // namespace rpos
