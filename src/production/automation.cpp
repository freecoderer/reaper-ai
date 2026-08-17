#include "production/automation.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace rpos {
namespace {

std::string alnum_key(const std::string& name) {
  std::string key;
  key.reserve(name.size());
  for (unsigned char c : name) {
    if (std::isalnum(c)) {
      key.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  return key;
}

void add_point(AutomationPlan* out, double time_seconds, double normalized, bool from_current) {
  AutomationPointSpec point;
  point.time_seconds = time_seconds;
  point.normalized = std::min(1.0, std::max(0.0, normalized));
  point.from_current = from_current;
  out->points.push_back(point);
}

}  // namespace

std::optional<AutomationIntent> automation_intent_from_name(const std::string& name) {
  const std::string key = alnum_key(name);
  if (key == "increasereverb" || key == "increasereverbintosection" || key == "risewet") {
    return AutomationIntent::IncreaseReverb;
  }
  if (key == "risefeedback" || key == "risedelayfeedback" || key == "increasedelayfeedback") {
    return AutomationIntent::RiseFeedback;
  }
  if (key == "onlyinsection" || key == "restricteffecttosection" || key == "gate" ||
      key == "onlyinrange") {
    return AutomationIntent::OnlyInSection;
  }
  return std::nullopt;
}

const char* automation_intent_name(AutomationIntent intent) {
  switch (intent) {
    case AutomationIntent::IncreaseReverb:
      return "increase_reverb";
    case AutomationIntent::RiseFeedback:
      return "rise_feedback";
    case AutomationIntent::OnlyInSection:
      return "only_in_section";
  }
  return "unknown";
}

std::string automation_undo_label(AutomationIntent intent) {
  switch (intent) {
    case AutomationIntent::IncreaseReverb:
      return "AI: Automate reverb";
    case AutomationIntent::RiseFeedback:
      return "AI: Automate delay feedback";
    case AutomationIntent::OnlyInSection:
      return "AI: Automate effect range";
  }
  return "AI: Effect automation";
}

const char* automation_param_role(AutomationIntent intent) {
  switch (intent) {
    case AutomationIntent::IncreaseReverb:
      return "wet";
    case AutomationIntent::RiseFeedback:
      return "feedback";
    case AutomationIntent::OnlyInSection:
      return "wet";
  }
  return "wet";
}

const char* automation_capability_label(AutomationIntent intent) {
  switch (intent) {
    case AutomationIntent::IncreaseReverb:
    case AutomationIntent::OnlyInSection:
      return "reverb";
    case AutomationIntent::RiseFeedback:
      return "delay";
  }
  return "reverb";
}

std::vector<std::string> automation_capabilities(AutomationIntent intent) {
  switch (intent) {
    case AutomationIntent::IncreaseReverb:
    case AutomationIntent::OnlyInSection:
      return {"reverb", "space", "ambience"};
    case AutomationIntent::RiseFeedback:
      return {"delay", "echo"};
  }
  return {"reverb"};
}

const char* envelope_shape_name(int shape) {
  switch (shape) {
    case 0:
      return "linear";
    case 1:
      return "square";
    case 2:
      return "slow";
    case 3:
      return "fast_start";
    case 4:
      return "fast_end";
    case 5:
      return "bezier";
    default:
      return "linear";
  }
}

std::optional<int> envelope_shape_from_name(const std::string& name) {
  std::string key;
  key.reserve(name.size());
  for (unsigned char c : name) {
    if (c != '_' && c != '-' && c != ' ') {
      key.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  if (key.empty() || key == "linear") {
    return 0;
  }
  if (key == "square" || key == "step") {
    return 1;
  }
  if (key == "slow" || key == "slowstartend") {
    return 2;
  }
  if (key == "faststart") {
    return 3;
  }
  if (key == "fastend") {
    return 4;
  }
  if (key == "bezier") {
    return 5;
  }
  return std::nullopt;
}

std::string validate_automation_spec(const AutomationSpec& spec) {
  if (!std::isfinite(spec.amount) || spec.amount < 0.01 || spec.amount > 1.0) {
    return "apply_effect_automation.amount must be between 0.01 and 1.0.";
  }
  if (!spec.plugin.empty() && spec.plugin.size() > 256) {
    return "apply_effect_automation.plugin must be 1-256 characters.";
  }
  if (spec.track_id.empty() && spec.target.empty()) {
    return "apply_effect_automation requires trackId or target.";
  }
  if (!std::isfinite(spec.start_seconds) || !std::isfinite(spec.end_seconds) ||
      spec.end_seconds <= spec.start_seconds) {
    return "apply_effect_automation range end must be after start.";
  }
  if (spec.end_seconds - spec.start_seconds > 86400.0) {
    return "apply_effect_automation range is too long.";
  }
  if (spec.start_seconds < 0.0) {
    return "apply_effect_automation range start must be >= 0.";
  }
  return {};
}

bool compile_automation(const AutomationSpec& spec, const std::vector<SoundTrackState>& tracks,
                        const std::vector<PluginDescription>& catalog, AutomationPlan* out) {
  if (!out) {
    return false;
  }
  *out = AutomationPlan{};
  const std::string spec_error = validate_automation_spec(spec);
  if (!spec_error.empty()) {
    out->error = spec_error;
    return false;
  }

  const std::string key = !spec.track_id.empty() ? spec.track_id : spec.target;
  const SoundTrackState* track = find_sound_track(tracks, key);
  if (!track) {
    out->error = "Target track was not found.";
    return false;
  }

  const std::string label = automation_capability_label(spec.intent);
  auto picked = pick_plugin_by_capability(automation_capabilities(spec.intent), track, catalog, spec.plugin);
  if (!picked) {
    if (!spec.plugin.empty()) {
      out->error = std::string("No installed plugin matching '") + spec.plugin + "' provides " + label + ".";
    } else {
      out->error = std::string("No installed plugin provides ") + label + ".";
    }
    return false;
  }

  out->track_id = track->id;
  out->plugin_id = picked->plugin.plugin_id;
  out->plugin_name = picked->plugin.name;
  out->short_name = picked->plugin.short_name.empty() ? picked->plugin.name : picked->plugin.short_name;
  out->ident = picked->plugin.ident;
  out->capability = label;
  out->param_role = automation_param_role(spec.intent);
  out->reuse = picked->already_on_track;
  out->replace = spec.replace;
  out->start_seconds = spec.start_seconds;
  out->end_seconds = spec.end_seconds;

  const double target = param_role_target_normalized(out->param_role, spec.amount);
  const double start = spec.start_seconds;
  const double end = spec.end_seconds;
  const double hold = spec.hold_end_seconds > end ? spec.hold_end_seconds : -1.0;
  const double span = end - start;
  const double pad = std::min(0.05, std::max(0.01, span * 0.05));

  switch (spec.intent) {
    case AutomationIntent::IncreaseReverb:
    case AutomationIntent::RiseFeedback:
      add_point(out, start, 0.12, true);
      add_point(out, end, target, false);
      if (hold > end) {
        add_point(out, hold, target, false);
      }
      return true;
    case AutomationIntent::OnlyInSection: {
      const double before = std::max(0.0, start - pad);
      add_point(out, before, 0.0, false);
      if (before + 1e-4 < start) {
        add_point(out, start, target, false);
      } else {
        out->points.back().normalized = target;
        out->points.back().time_seconds = start;
      }
      add_point(out, end, target, false);
      add_point(out, end + pad, 0.0, false);
      return true;
    }
  }
  out->error = "Unknown automation intent.";
  return false;
}

}  // namespace rpos
