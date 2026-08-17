#include "production/automation.h"

#include "plugins/capabilities.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

namespace {

bool close(double actual, double expected, double tol) {
  return std::fabs(actual - expected) <= tol;
}

rpos::SoundTrackState make_track(const char* id, const char* name) {
  rpos::SoundTrackState track;
  track.id = id;
  track.name = name;
  track.volume = 1.0;
  return track;
}

}  // namespace

int main() {
  CHECK(rpos::automation_intent_from_name("increase_reverb").has_value());
  CHECK(*rpos::automation_intent_from_name("IncreaseReverbIntoSection") ==
        rpos::AutomationIntent::IncreaseReverb);
  CHECK(*rpos::automation_intent_from_name("rise_feedback") == rpos::AutomationIntent::RiseFeedback);
  CHECK(*rpos::automation_intent_from_name("only_in_section") == rpos::AutomationIntent::OnlyInSection);
  CHECK(!rpos::automation_intent_from_name("make_dreamier"));
  CHECK(std::string(rpos::automation_intent_name(rpos::AutomationIntent::IncreaseReverb)) ==
        "increase_reverb");
  CHECK(rpos::envelope_shape_from_name("linear").value_or(-1) == 0);
  CHECK(rpos::envelope_shape_from_name("fast_start").value_or(-1) == 3);
  CHECK(!rpos::envelope_shape_from_name("sine"));
  CHECK(rpos::param_role_matches("Feedback", "feedback"));
  CHECK(close(rpos::param_role_target_normalized("feedback", 0.6), 0.60, 1e-9));

  const auto reaverbate = rpos::describe_plugin("VST: ReaVerbate (Cockos)", "vst:reaverbate.dll");
  const auto readelay = rpos::describe_plugin("VST: ReaDelay (Cockos)", "vst:readelay.dll");
  const auto reaeq = rpos::describe_plugin("VST: ReaEQ (Cockos)", "vst:reaeq.dll");
  const std::vector<rpos::PluginDescription> catalog = {reaeq, reaverbate, readelay};
  const std::vector<rpos::SoundTrackState> tracks = {
      make_track("track_g", "Guitar"),
      make_track("track_b", "Bass"),
  };

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::IncreaseReverb;
    spec.target = "guitar";
    spec.amount = 0.6;
    spec.start_seconds = 0.0;
    spec.end_seconds = 8.0;
    rpos::AutomationPlan plan;
    CHECK(rpos::compile_automation(spec, tracks, catalog, &plan));
    CHECK(plan.track_id == "track_g");
    CHECK(plan.capability == std::string("reverb"));
    CHECK(plan.param_role == std::string("wet"));
    CHECK(plan.points.size() >= 2);
    CHECK(plan.points.front().time_seconds == 0.0);
    CHECK(plan.points.back().time_seconds >= 8.0 - 1e-9);
    CHECK(plan.points.back().normalized > plan.points.front().normalized || plan.points.front().from_current);
    CHECK(plan.short_name.find("ReaVerbate") != std::string::npos ||
          plan.plugin_name.find("ReaVerbate") != std::string::npos);
  }

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::IncreaseReverb;
    spec.target = "guitar";
    spec.start_seconds = 0.0;
    spec.end_seconds = 8.0;
    spec.hold_end_seconds = 16.0;
    rpos::AutomationPlan plan;
    CHECK(rpos::compile_automation(spec, tracks, catalog, &plan));
    CHECK(plan.points.size() == 3);
    CHECK(close(plan.points.back().time_seconds, 16.0, 1e-9));
  }

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::RiseFeedback;
    spec.target = "guitar";
    spec.start_seconds = 4.0;
    spec.end_seconds = 8.0;
    rpos::AutomationPlan plan;
    CHECK(rpos::compile_automation(spec, tracks, catalog, &plan));
    CHECK(plan.capability == std::string("delay"));
    CHECK(plan.param_role == std::string("feedback"));
    CHECK(plan.points.size() == 2);
  }

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::OnlyInSection;
    spec.target = "guitar";
    spec.start_seconds = 8.0;
    spec.end_seconds = 16.0;
    rpos::AutomationPlan plan;
    CHECK(rpos::compile_automation(spec, tracks, catalog, &plan));
    CHECK(plan.points.size() >= 3);
    CHECK(plan.points.front().normalized == 0.0);
    CHECK(plan.points.back().normalized == 0.0);
    bool peaked = false;
    for (const rpos::AutomationPointSpec& point : plan.points) {
      if (point.normalized > 0.2) {
        peaked = true;
      }
    }
    CHECK(peaked);
  }

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::IncreaseReverb;
    spec.target = "missing";
    spec.start_seconds = 0.0;
    spec.end_seconds = 4.0;
    rpos::AutomationPlan plan;
    CHECK(!rpos::compile_automation(spec, tracks, catalog, &plan));
    CHECK(plan.error.find("not found") != std::string::npos);
  }

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::IncreaseReverb;
    spec.target = "guitar";
    spec.start_seconds = 0.0;
    spec.end_seconds = 4.0;
    spec.plugin = "DefinitelyNotInstalledXYZ";
    rpos::AutomationPlan plan;
    CHECK(!rpos::compile_automation(spec, tracks, catalog, &plan));
    CHECK(plan.error.find("matching") != std::string::npos);
  }

  {
    rpos::AutomationSpec spec;
    spec.intent = rpos::AutomationIntent::IncreaseReverb;
    spec.target = "guitar";
    spec.start_seconds = 8.0;
    spec.end_seconds = 8.0;
    CHECK(!rpos::validate_automation_spec(spec).empty());
  }

  std::printf("automation_tests: ok\n");
  return 0;
}
