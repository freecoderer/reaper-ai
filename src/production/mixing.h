#pragma once

#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr double kDefaultMixAmount = 0.6;
inline constexpr const char* kDefaultReverbBusName = "AI Reverb";

enum class MixIntent {
  BalanceTracks,
  AdjustEq,
  CompressTrack,
  SetPan,
  CreateSend,
  SetReverb,
  ReduceMasking,
  MoveBackward,
  MoveForward,
  IncreaseClarity,
};

enum class MixActionKind {
  SetVolume,
  SetPan,
  EnsureEq,
  SetEqBand,
  EnsureComp,
  SetFxParam,
  EnsureBus,
  EnsureSend,
};

struct MixEqBand {
  int band_type = 2;
  int band_index = 0;
  double freq_hz = 3000.0;
  double gain_db = 3.0;
  double q = 0.7;
  bool enabled = true;
};

struct MixTrackState {
  std::string id;
  std::string name;
  double volume = 1.0;
  double pan = 0.0;
  bool has_eq = false;
  bool has_comp = false;
  bool has_reverb = false;
};

struct MixSpec {
  MixIntent intent = MixIntent::MoveBackward;
  std::string track_id;
  std::string target;
  std::string other_track_id;
  std::string other;
  std::string dest_track_id;
  std::string dest_name;
  double amount = kDefaultMixAmount;
  std::optional<double> pan;
  std::optional<double> gain_db;
  std::string band;
};

struct MixAction {
  MixActionKind kind{};
  std::string track_id;
  std::string dest_track_id;
  std::string bus_name;
  std::string fx_name;
  std::string param_name;
  double volume = 1.0;
  double pan = 0.0;
  double send_volume = 0.25;
  double param_value = 0.0;
  MixEqBand eq;
};

struct MixPlan {
  std::vector<MixAction> actions;
  std::string primary_track_id;
  std::string other_track_id;
  std::string dest_track_id;
  std::string error;
};

std::string ascii_lower(std::string value);
std::string mix_role_key(const std::string& name);
int mix_name_score(const std::string& track_name, const std::string& query);
const MixTrackState* find_mix_track(const std::vector<MixTrackState>& tracks, const std::string& id_or_query);
bool is_mix_return_track(const MixTrackState& track);

std::optional<MixIntent> mix_intent_from_name(const std::string& name);
const char* mix_intent_name(MixIntent intent);
std::string mix_undo_label(MixIntent intent);
std::string validate_mix_spec(const MixSpec& spec, bool require_resolved_target);
bool compile_mix(const MixSpec& spec, const std::vector<MixTrackState>& tracks, MixPlan* out);

}  // namespace rpos
