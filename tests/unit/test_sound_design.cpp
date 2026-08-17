#include "production/sound_design.h"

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

rpos::SoundTrackState make_track(const char* id, const char* name, double volume = 1.0) {
  rpos::SoundTrackState track;
  track.id = id;
  track.name = name;
  track.volume = volume;
  return track;
}

const rpos::SoundAction* find_kind(const rpos::SoundPlan& plan, rpos::SoundActionKind kind) {
  for (const rpos::SoundAction& action : plan.actions) {
    if (action.kind == kind) {
      return &action;
    }
  }
  return nullptr;
}

int count_kind(const rpos::SoundPlan& plan, rpos::SoundActionKind kind) {
  int count = 0;
  for (const rpos::SoundAction& action : plan.actions) {
    if (action.kind == kind) {
      ++count;
    }
  }
  return count;
}

bool slot_has_capability(const rpos::SoundPlan& plan, const char* capability) {
  for (const rpos::SoundChainSlot& slot : plan.slots) {
    if (slot.capability == capability) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  CHECK(rpos::sound_intent_from_name("make_dreamier").has_value());
  CHECK(*rpos::sound_intent_from_name("MakeDreamier") == rpos::SoundIntent::MakeDreamier);
  CHECK(*rpos::sound_intent_from_name("increase_reverb") == rpos::SoundIntent::IncreaseReverb);
  CHECK(*rpos::sound_intent_from_name("copy_fx_chain") == rpos::SoundIntent::CopyFxChain);
  CHECK(!rpos::sound_intent_from_name("balance"));
  CHECK(std::string(rpos::sound_intent_name(rpos::SoundIntent::MakeDreamier)) == "make_dreamier");

  CHECK(rpos::param_role_matches("Wet", "wet"));
  CHECK(rpos::param_role_matches("Dry/Wet", "wet"));
  CHECK(rpos::param_role_matches("Mix", "wet"));
  CHECK(!rpos::param_role_matches("Bypass", "wet"));
  CHECK(rpos::param_role_matches("Decay", "decay"));
  CHECK(!rpos::param_role_matches("Predelay", "decay"));
  CHECK(rpos::param_role_matches("Drive", "drive"));
  CHECK(rpos::param_role_score("Wet", "wet") > rpos::param_role_score("Mix", "wet"));
  CHECK(close(rpos::param_role_target_normalized("wet", 0.6), 0.62, 1e-9));

  const auto reaeq = rpos::describe_plugin("VST: ReaEQ (Cockos)", "vst:reaeq.dll");
  const auto reaverbate = rpos::describe_plugin("VST: ReaVerbate (Cockos)", "vst:reaverbate.dll");
  const auto readelay = rpos::describe_plugin("VST: ReaDelay (Cockos)", "vst:readelay.dll");
  const auto valhalla = rpos::describe_plugin("VST: Hall Reverb (Valhalla DSP)", "vst:valhalla.dll");
  const auto distortion = rpos::describe_plugin("JS: distortion/distortion", "JS:distortion/distortion");
  const auto video = rpos::describe_plugin("Video processor", "Video processor");
  CHECK(rpos::plugin_usable_in_chain(reaverbate));
  CHECK(rpos::plugin_has_capability(valhalla, "reverb"));
  CHECK(rpos::plugin_vendor_from_name(valhalla.name) == "Valhalla DSP");
  CHECK(!rpos::plugin_usable_in_chain(video));
  CHECK(rpos::plugin_has_capability(distortion, "distortion"));

  const std::vector<rpos::PluginDescription> catalog = {valhalla, video, reaeq, reaverbate, readelay,
                                                        distortion};
  const std::vector<rpos::SoundTrackState> tracks = {
      make_track("track_g", "Guitar"),
      make_track("track_b", "Bass"),
      make_track("track_d", "Drums"),
      make_track("track_g2", "Guitar 2"),
  };

  {
    auto picked = rpos::pick_plugin_by_capability({"reverb", "space"}, nullptr, catalog, "");
    CHECK(picked.has_value());
    CHECK(picked->plugin.plugin_id == reaverbate.plugin_id);
    CHECK(!picked->already_on_track);
  }

  {
    auto picked = rpos::pick_plugin_by_capability({"reverb"}, nullptr, catalog, "valhalla");
    CHECK(picked.has_value());
    CHECK(picked->plugin.plugin_id == valhalla.plugin_id);
  }

  {
    rpos::SoundTrackState guitar = tracks[0];
    rpos::SoundTrackFx fx;
    fx.index = 0;
    fx.name = valhalla.name;
    fx.ident = valhalla.ident;
    fx.plugin_id = valhalla.plugin_id;
    fx.vendor = valhalla.vendor;
    fx.capabilities = valhalla.capabilities;
    guitar.fx.push_back(fx);
    auto picked = rpos::pick_plugin_by_capability({"reverb"}, &guitar, catalog, "");
    CHECK(picked.has_value());
    CHECK(picked->already_on_track);
    CHECK(picked->plugin.plugin_id == valhalla.plugin_id);
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::MakeDreamier;
    spec.target = "guitar";
    spec.amount = 0.6;
    rpos::SoundPlan plan;
    CHECK(rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(plan.primary_track_id == "track_g");
    CHECK(find_kind(plan, rpos::SoundActionKind::EnsureFx));
    CHECK(slot_has_capability(plan, "reverb"));
    CHECK(find_kind(plan, rpos::SoundActionKind::BindParam));
    bool named_reaverbate = false;
    for (const rpos::SoundChainSlot& slot : plan.slots) {
      if (slot.capability == "reverb") {
        CHECK(slot.short_name.find("ReaVerbate") != std::string::npos ||
              slot.name.find("ReaVerbate") != std::string::npos);
        named_reaverbate = true;
      }
    }
    CHECK(named_reaverbate);
    bool hard_coded_valhalla_decay = false;
    for (const rpos::SoundAction& action : plan.actions) {
      if (action.param_role == "decay" && action.plugin_name.find("Valhalla") != std::string::npos) {
        hard_coded_valhalla_decay = true;
      }
    }
    CHECK(!hard_coded_valhalla_decay);
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::IncreaseReverb;
    spec.track_id = "track_g";
    spec.plugin = "valhalla";
    rpos::SoundPlan plan;
    CHECK(rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(plan.slots.size() == 1);
    CHECK(plan.slots[0].name.find("Valhalla") != std::string::npos);
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::IncreaseDistortion;
    spec.target = "guitar";
    rpos::SoundPlan plan;
    CHECK(rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(slot_has_capability(plan, "distortion"));
    const rpos::SoundAction* bind = find_kind(plan, rpos::SoundActionKind::BindParam);
    CHECK(bind);
    CHECK(bind->param_role == "drive");
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::CreateTelephoneEffect;
    spec.target = "guitar";
    rpos::SoundPlan plan;
    CHECK(rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(slot_has_capability(plan, "eq"));
    CHECK(count_kind(plan, rpos::SoundActionKind::SetEqBand) >= 2);
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::MoveBackward;
    spec.target = "guitar";
    spec.amount = 0.6;
    rpos::SoundPlan plan;
    CHECK(rpos::compile_sound(spec, tracks, catalog, &plan));
    const rpos::SoundAction* volume = find_kind(plan, rpos::SoundActionKind::SetVolume);
    CHECK(volume);
    CHECK(volume->volume < 1.0);
    CHECK(slot_has_capability(plan, "reverb"));
    CHECK(!find_kind(plan, rpos::SoundActionKind::CopyChain));
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::CopyFxChain;
    spec.source = "guitar";
    spec.target = "Guitar 2";
    rpos::SoundPlan plan;
    CHECK(rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(plan.source_track_id == "track_g");
    CHECK(plan.primary_track_id == "track_g2");
    const rpos::SoundAction* copy = find_kind(plan, rpos::SoundActionKind::CopyChain);
    CHECK(copy);
    CHECK(copy->source_track_id == "track_g");
    CHECK(copy->track_id == "track_g2");
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::MakeDreamier;
    spec.target = "missing";
    rpos::SoundPlan plan;
    CHECK(!rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(plan.error.find("not found") != std::string::npos);
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::IncreaseDistortion;
    spec.target = "guitar";
    const std::vector<rpos::PluginDescription> no_dist = {reaeq, reaverbate, video};
    rpos::SoundPlan plan;
    CHECK(!rpos::compile_sound(spec, tracks, no_dist, &plan));
    CHECK(plan.error.find("plugin") != std::string::npos);
  }

  {
    rpos::SoundSpec spec;
    spec.intent = rpos::SoundIntent::IncreaseReverb;
    spec.target = "guitar";
    spec.plugin = "DefinitelyNotInstalledXYZ";
    rpos::SoundPlan plan;
    CHECK(!rpos::compile_sound(spec, tracks, catalog, &plan));
    CHECK(plan.error.find("matching") != std::string::npos);
  }

  std::printf("sound_design_tests: ok\n");
  return 0;
}
