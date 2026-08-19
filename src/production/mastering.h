#pragma once

#include "analysis/mix.h"

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr double kMasterStreamingLufs = -14.0;
inline constexpr double kMasterLoudLufs = -9.0;
inline constexpr double kMasterTruePeakDb = -1.0;
inline constexpr double kMasterMinVolume = 0.05;
inline constexpr double kMasterMaxVolume = 4.0;

enum class MasterIntent {
  Streaming,
  Dynamic,
  Loud,
};

enum class MasterActionKind {
  SetMasterVolume,
  EnsureFx,
  SetFxParam,
};

struct MasterTargets {
  double integrated_lufs = kMasterStreamingLufs;
  double true_peak_db = kMasterTruePeakDb;
  double max_gain_db = 8.0;
  double max_crest_loss_db = 8.0;
  bool keep_dynamic = true;
};

struct MasterAction {
  MasterActionKind kind{};
  std::string fx_name;
  std::string param_name;
  double volume = 1.0;
  double param_value = 0.0;
};

struct MasterPlan {
  bool ok = false;
  std::string error;
  std::string intent;
  MasterTargets targets;
  double gain_db = 0.0;
  double master_volume = 1.0;
  std::vector<MasterAction> actions;
};

struct MasterVerification {
  bool ok = false;
  bool intent_passed = false;
  std::string error;
  MixAnalysis before;
  MixAnalysis after;
  double d_integrated_lufs = 0.0;
  double d_true_peak_db = 0.0;
  double d_crest_db = 0.0;
  std::vector<std::string> evidence;
  std::vector<std::string> failures;
};

std::optional<MasterIntent> master_intent_from_name(const std::string& name);
const char* master_intent_name(MasterIntent intent);
std::string master_undo_label(MasterIntent intent);
MasterTargets master_targets_for(MasterIntent intent, std::optional<bool> keep_dynamic);
bool compile_master(const MixAnalysis& before, MasterIntent intent, double current_master_volume,
                    std::optional<bool> keep_dynamic, MasterPlan* out);
MasterVerification verify_master(const MixAnalysis& before, const MixAnalysis& after, const MasterPlan& plan);
nlohmann::json master_plan_json(const MasterPlan& plan);
nlohmann::json master_verification_json(const MasterVerification& verification);

}  // namespace rpos
