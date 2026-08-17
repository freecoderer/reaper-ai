#pragma once

#include "production/sound_design.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr double kDefaultAutomationAmount = 0.6;
inline constexpr double kDefaultAutomationLeadBars = 4.0;
inline constexpr double kDefaultFeedbackBars = 2.0;

enum class AutomationIntent {
  IncreaseReverb,
  RiseFeedback,
  OnlyInSection,
};

enum class AutomationShapeKind {
  Rise,
  Gate,
};

struct AutomationPointSpec {
  double time_seconds = 0.0;
  double normalized = 0.0;
  bool from_current = false;
};

struct AutomationSpec {
  AutomationIntent intent = AutomationIntent::IncreaseReverb;
  std::string track_id;
  std::string target;
  std::string plugin;
  std::string fx_id;
  double amount = kDefaultAutomationAmount;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
  double hold_end_seconds = -1.0;
  bool replace = true;
};

struct AutomationPlan {
  std::string track_id;
  std::string plugin_id;
  std::string plugin_name;
  std::string short_name;
  std::string ident;
  std::string capability;
  std::string param_role;
  bool reuse = false;
  bool replace = true;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
  std::vector<AutomationPointSpec> points;
  std::string error;
};

std::optional<AutomationIntent> automation_intent_from_name(const std::string& name);
const char* automation_intent_name(AutomationIntent intent);
std::string automation_undo_label(AutomationIntent intent);
const char* automation_param_role(AutomationIntent intent);
const char* automation_capability_label(AutomationIntent intent);
std::vector<std::string> automation_capabilities(AutomationIntent intent);
const char* envelope_shape_name(int shape);
std::optional<int> envelope_shape_from_name(const std::string& name);
std::string validate_automation_spec(const AutomationSpec& spec);
bool compile_automation(const AutomationSpec& spec, const std::vector<SoundTrackState>& tracks,
                        const std::vector<PluginDescription>& catalog, AutomationPlan* out);

}  // namespace rpos
