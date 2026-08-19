#include "production/mastering.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace rpos {
namespace {

double clamp_finite(double value, double lo, double hi, double fallback) {
  if (!std::isfinite(value)) {
    return fallback;
  }
  return (std::min)(hi, (std::max)(lo, value));
}

double db_to_amp(double db) {
  return std::pow(10.0, db / 20.0);
}

std::string alnum_lower(const std::string& name) {
  std::string key;
  key.reserve(name.size());
  for (unsigned char c : name) {
    if (std::isalnum(c)) {
      key.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  return key;
}

void add_ensure(MasterPlan* out, const char* fx_name) {
  MasterAction action;
  action.kind = MasterActionKind::EnsureFx;
  action.fx_name = fx_name;
  out->actions.push_back(std::move(action));
}

void add_param(MasterPlan* out, const char* fx_name, const char* param, double value) {
  MasterAction action;
  action.kind = MasterActionKind::SetFxParam;
  action.fx_name = fx_name;
  action.param_name = param;
  action.param_value = value;
  out->actions.push_back(std::move(action));
}

const char* action_kind_name(MasterActionKind kind) {
  switch (kind) {
    case MasterActionKind::SetMasterVolume:
      return "set_master_volume";
    case MasterActionKind::EnsureFx:
      return "ensure_fx";
    case MasterActionKind::SetFxParam:
      return "set_fx_param";
  }
  return "unknown";
}

}  // namespace

std::optional<MasterIntent> master_intent_from_name(const std::string& name) {
  const std::string key = alnum_lower(name);
  if (key.empty() || key == "streaming" || key == "stream" || key == "streamingmaster") {
    return MasterIntent::Streaming;
  }
  if (key == "dynamic" || key == "keepdynamic" || key == "keepitdynamic") {
    return MasterIntent::Dynamic;
  }
  if (key == "loud" || key == "louder" || key == "hot") {
    return MasterIntent::Loud;
  }
  return std::nullopt;
}

const char* master_intent_name(MasterIntent intent) {
  switch (intent) {
    case MasterIntent::Streaming:
      return "streaming";
    case MasterIntent::Dynamic:
      return "dynamic";
    case MasterIntent::Loud:
      return "loud";
  }
  return "streaming";
}

std::string master_undo_label(MasterIntent intent) {
  return std::string("AI: Apply master (") + master_intent_name(intent) + ")";
}

MasterTargets master_targets_for(MasterIntent intent, std::optional<bool> keep_dynamic) {
  MasterTargets targets;
  const bool dynamic = keep_dynamic.value_or(intent != MasterIntent::Loud);
  targets.keep_dynamic = dynamic;
  targets.true_peak_db = kMasterTruePeakDb;
  if (intent == MasterIntent::Loud && !dynamic) {
    targets.integrated_lufs = kMasterLoudLufs;
    targets.max_gain_db = 14.0;
    targets.max_crest_loss_db = 14.0;
  } else {
    targets.integrated_lufs = kMasterStreamingLufs;
    targets.max_gain_db = 8.0;
    targets.max_crest_loss_db = 8.0;
  }
  return targets;
}

bool compile_master(const MixAnalysis& before, MasterIntent intent, double current_master_volume,
                    std::optional<bool> keep_dynamic, MasterPlan* out) {
  if (!out) {
    return false;
  }
  *out = MasterPlan{};
  out->intent = master_intent_name(intent);
  out->targets = master_targets_for(intent, keep_dynamic);
  if (!before.ok || before.silent) {
    out->error = before.error.empty() ? "Mix analysis is silent or failed." : before.error;
    return false;
  }

  const double current_lufs = before.integrated_lufs;
  double gain_db = 0.0;
  if (std::isfinite(current_lufs) && current_lufs < out->targets.integrated_lufs - 0.5) {
    gain_db = out->targets.integrated_lufs - current_lufs;
    if (!std::isfinite(gain_db) || gain_db < 0.0) {
      gain_db = 0.0;
    }
    gain_db = (std::min)(out->targets.max_gain_db, gain_db);
  }

  const double current_vol = clamp_finite(current_master_volume, kMasterMinVolume, kMasterMaxVolume, 1.0);
  const double next_vol =
      clamp_finite(current_vol * db_to_amp(gain_db), kMasterMinVolume, kMasterMaxVolume, current_vol);
  out->gain_db = gain_db;
  out->master_volume = next_vol;

  if (std::fabs(next_vol - current_vol) > 0.001) {
    MasterAction volume;
    volume.kind = MasterActionKind::SetMasterVolume;
    volume.volume = next_vol;
    out->actions.push_back(volume);
  }

  if (intent == MasterIntent::Loud && !out->targets.keep_dynamic) {
    add_ensure(out, "ReaComp");
    const double thresh = clamp_finite(before.rms_db + 2.0, -48.0, -6.0, -18.0);
    add_param(out, "ReaComp", "thresh", thresh);
    add_param(out, "ReaComp", "ratio", 4.0);
  }

  add_ensure(out, "ReaLimit");
  add_param(out, "ReaLimit", "ceiling", out->targets.true_peak_db);
  add_param(out, "ReaLimit", "thresh", out->targets.true_peak_db);

  out->ok = true;
  return true;
}

MasterVerification verify_master(const MixAnalysis& before, const MixAnalysis& after, const MasterPlan& plan) {
  MasterVerification v;
  v.before = before;
  v.after = after;
  v.d_integrated_lufs = after.integrated_lufs - before.integrated_lufs;
  v.d_true_peak_db = after.true_peak_db - before.true_peak_db;
  v.d_crest_db = after.crest_db - before.crest_db;

  if (!after.ok || after.silent) {
    v.error = after.error.empty() ? "Mastered render is silent or failed." : after.error;
    v.failures.push_back(v.error);
    return v;
  }
  if (!before.ok || before.silent) {
    v.error = "Before analysis is silent or failed.";
    v.failures.push_back(v.error);
    return v;
  }

  v.ok = true;
  const double target = plan.targets.integrated_lufs;
  const double before_err = std::fabs(before.integrated_lufs - target);
  const double after_err = std::fabs(after.integrated_lufs - target);
  const bool louder = after.integrated_lufs > before.integrated_lufs + 0.35;
  const bool closer_or_equal = after_err <= before_err + 0.05;
  const bool toward_target = louder || closer_or_equal;
  const bool peak_safe = after.true_peak_db <= -0.15 || after.sample_peak_db <= -0.15;
  const bool not_crushed = after.crest_db + 1e-6 >= before.crest_db - plan.targets.max_crest_loss_db;
  const bool not_loud_war = !plan.targets.keep_dynamic || after.integrated_lufs <= -8.0;

  if (toward_target) {
    v.evidence.push_back("Integrated loudness moved toward the delivery target or stayed in window.");
  } else {
    v.failures.push_back("Integrated loudness did not move toward the delivery target.");
  }
  if (peak_safe) {
    v.evidence.push_back("True peak stayed below clipping.");
  } else {
    v.failures.push_back("True peak is not safely below 0 dBTP.");
  }
  if (not_crushed) {
    v.evidence.push_back("Crest factor was preserved within the intent budget.");
  } else {
    v.failures.push_back("Dynamics were crushed beyond the intent budget.");
  }
  if (not_loud_war) {
    v.evidence.push_back("Streaming/dynamic intent did not push into a loudness-war window.");
  } else {
    v.failures.push_back("Result is too loud for a dynamic streaming master.");
  }

  v.intent_passed = toward_target && peak_safe && not_crushed && not_loud_war;
  return v;
}

nlohmann::json master_plan_json(const MasterPlan& plan) {
  nlohmann::json actions = nlohmann::json::array();
  for (const MasterAction& action : plan.actions) {
    nlohmann::json row = {{"kind", action_kind_name(action.kind)}};
    if (!action.fx_name.empty()) {
      row["fxName"] = action.fx_name;
    }
    if (!action.param_name.empty()) {
      row["param"] = action.param_name;
      row["value"] = action.param_value;
    }
    if (action.kind == MasterActionKind::SetMasterVolume) {
      row["volume"] = action.volume;
    }
    actions.push_back(std::move(row));
  }
  return {
      {"ok", plan.ok},
      {"error", plan.error},
      {"intent", plan.intent},
      {"gainDb", plan.gain_db},
      {"masterVolume", plan.master_volume},
      {"targets",
       {{"integratedLufs", plan.targets.integrated_lufs},
        {"truePeakDb", plan.targets.true_peak_db},
        {"maxGainDb", plan.targets.max_gain_db},
        {"maxCrestLossDb", plan.targets.max_crest_loss_db},
        {"keepDynamic", plan.targets.keep_dynamic}}},
      {"actions", std::move(actions)},
  };
}

nlohmann::json master_verification_json(const MasterVerification& verification) {
  nlohmann::json evidence = nlohmann::json::array();
  for (const std::string& row : verification.evidence) {
    evidence.push_back(row);
  }
  nlohmann::json failures = nlohmann::json::array();
  for (const std::string& row : verification.failures) {
    failures.push_back(row);
  }
  return {
      {"ok", verification.ok},
      {"error", verification.error},
      {"intentPassed", verification.intent_passed},
      {"verified", verification.intent_passed},
      {"before", mix_analysis_json(verification.before)},
      {"after", mix_analysis_json(verification.after)},
      {"delta",
       {{"integratedLufs", verification.d_integrated_lufs},
        {"truePeakDb", verification.d_true_peak_db},
        {"crestDb", verification.d_crest_db}}},
      {"evidence", std::move(evidence)},
      {"failures", std::move(failures)},
  };
}

}  // namespace rpos
