#pragma once

#include "plugins/capabilities.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr double kDefaultSoundAmount = 0.6;

enum class SoundIntent {
  MakeDreamier,
  MoveBackward,
  IncreaseReverb,
  IncreaseDistortion,
  CreateTelephoneEffect,
  CopyFxChain,
};

enum class SoundActionKind {
  EnsureFx,
  BindParam,
  SetVolume,
  SetEqBand,
  CopyChain,
};

struct SoundEqBand {
  int band_type = 2;
  int band_index = 0;
  double freq_hz = 3000.0;
  double gain_db = 0.0;
  double q = 0.7;
  bool enabled = true;
};

struct SoundTrackFx {
  std::string id;
  int index = 0;
  std::string name;
  std::string ident;
  std::string plugin_id;
  std::string type;
  std::string vendor;
  std::vector<std::string> capabilities;
};

struct SoundTrackState {
  std::string id;
  std::string name;
  double volume = 1.0;
  std::vector<SoundTrackFx> fx;
};

struct SoundSpec {
  SoundIntent intent = SoundIntent::MakeDreamier;
  std::string track_id;
  std::string target;
  std::string source_track_id;
  std::string source;
  double amount = kDefaultSoundAmount;
  std::string plugin;
};

struct SoundAction {
  SoundActionKind kind{};
  std::string track_id;
  std::string source_track_id;
  std::string plugin_id;
  std::string plugin_name;
  std::string short_name;
  std::string ident;
  std::string capability;
  std::string param_role;
  double volume = 1.0;
  double normalized = 0.0;
  bool reuse = false;
  SoundEqBand eq;
};

struct SoundChainSlot {
  std::string plugin_id;
  std::string name;
  std::string short_name;
  std::string capability;
  bool reuse = false;
};

struct SoundPlan {
  std::vector<SoundAction> actions;
  std::vector<SoundChainSlot> slots;
  std::string primary_track_id;
  std::string source_track_id;
  std::string error;
};

struct PickedPlugin {
  PluginDescription plugin;
  bool already_on_track = false;
  int track_fx_index = -1;
};

std::optional<SoundIntent> sound_intent_from_name(const std::string& name);
const char* sound_intent_name(SoundIntent intent);
std::string sound_undo_label(SoundIntent intent);
std::string validate_sound_spec(const SoundSpec& spec);
const SoundTrackState* find_sound_track(const std::vector<SoundTrackState>& tracks,
                                        const std::string& id_or_query);

bool plugin_usable_in_chain(const PluginDescription& plugin);
std::optional<PickedPlugin> pick_plugin_by_capability(const std::vector<std::string>& capabilities,
                                                      const SoundTrackState* track,
                                                      const std::vector<PluginDescription>& catalog,
                                                      const std::string& constraint);

int param_role_score(const std::string& param_name, const std::string& role);
bool param_role_matches(const std::string& param_name, const std::string& role);
double param_role_target_normalized(const std::string& role, double amount);

bool compile_sound(const SoundSpec& spec, const std::vector<SoundTrackState>& tracks,
                   const std::vector<PluginDescription>& catalog, SoundPlan* out);

}  // namespace rpos
