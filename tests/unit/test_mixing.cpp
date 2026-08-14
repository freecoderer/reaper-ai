#include "production/mixing.h"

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

rpos::MixTrackState make_track(const char* id, const char* name, double volume = 1.0, double pan = 0.0) {
  rpos::MixTrackState track;
  track.id = id;
  track.name = name;
  track.volume = volume;
  track.pan = pan;
  return track;
}

const rpos::MixAction* find_kind(const rpos::MixPlan& plan, rpos::MixActionKind kind) {
  for (const rpos::MixAction& action : plan.actions) {
    if (action.kind == kind) {
      return &action;
    }
  }
  return nullptr;
}

int count_kind(const rpos::MixPlan& plan, rpos::MixActionKind kind) {
  int count = 0;
  for (const rpos::MixAction& action : plan.actions) {
    if (action.kind == kind) {
      ++count;
    }
  }
  return count;
}

}  // namespace

int main() {
  CHECK(rpos::mix_intent_from_name("move_backward").has_value());
  CHECK(rpos::mix_intent_from_name("MoveInstrumentBackward").has_value());
  CHECK(*rpos::mix_intent_from_name("clarity") == rpos::MixIntent::IncreaseClarity);
  CHECK(!rpos::mix_intent_from_name("make_dreamier"));
  CHECK(std::string(rpos::mix_intent_name(rpos::MixIntent::MoveBackward)) == "move_backward");
  CHECK(rpos::mix_name_score("Lead Guitar", "guitar") > 0);
  CHECK(rpos::mix_role_key("Kick") == "kick");
  CHECK(rpos::mix_role_key("Vox") == "vocal");

  const std::vector<rpos::MixTrackState> tracks = {
      make_track("track_g", "Guitar"),
      make_track("track_b", "Bass"),
      make_track("track_d", "Drums"),
  };

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::MoveBackward;
    spec.target = "guitar";
    spec.amount = 0.6;
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    CHECK(plan.primary_track_id == "track_g");
    const rpos::MixAction* volume = find_kind(plan, rpos::MixActionKind::SetVolume);
    CHECK(volume);
    CHECK(volume->volume < 1.0);
    CHECK(close(volume->volume, 0.7, 1e-9));
    CHECK(find_kind(plan, rpos::MixActionKind::EnsureBus));
    CHECK(find_kind(plan, rpos::MixActionKind::EnsureSend));
    CHECK(find_kind(plan, rpos::MixActionKind::EnsureEq) || find_kind(plan, rpos::MixActionKind::SetEqBand));
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::MoveForward;
    spec.track_id = "track_g";
    spec.amount = 0.6;
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    const rpos::MixAction* volume = find_kind(plan, rpos::MixActionKind::SetVolume);
    CHECK(volume);
    CHECK(volume->volume > 1.0);
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::SetPan;
    spec.target = "guitar";
    spec.pan = -0.35;
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    const rpos::MixAction* pan = find_kind(plan, rpos::MixActionKind::SetPan);
    CHECK(pan);
    CHECK(close(pan->pan, -0.35, 1e-9));
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::SetPan;
    spec.target = "guitar";
    rpos::MixPlan plan;
    CHECK(!rpos::compile_mix(spec, tracks, &plan));
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::ReduceMasking;
    spec.target = "bass";
    spec.other = "drums";
    spec.amount = 0.6;
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    CHECK(plan.primary_track_id == "track_b");
    CHECK(plan.other_track_id == "track_d");
    CHECK(count_kind(plan, rpos::MixActionKind::SetPan) == 2);
    CHECK(find_kind(plan, rpos::MixActionKind::SetEqBand));
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::IncreaseClarity;
    spec.target = "guitar";
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    const rpos::MixAction* eq = find_kind(plan, rpos::MixActionKind::SetEqBand);
    CHECK(eq);
    CHECK(eq->eq.gain_db > 0.0);
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::CompressTrack;
    spec.target = "vocal";
    rpos::MixPlan plan;
    CHECK(!rpos::compile_mix(spec, tracks, &plan));
    spec.target = "guitar";
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    CHECK(find_kind(plan, rpos::MixActionKind::EnsureComp));
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::SetReverb;
    spec.target = "guitar";
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    CHECK(find_kind(plan, rpos::MixActionKind::EnsureBus));
    CHECK(find_kind(plan, rpos::MixActionKind::EnsureSend));
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::CreateSend;
    spec.target = "guitar";
    spec.dest_track_id = "track_d";
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    const rpos::MixAction* send = find_kind(plan, rpos::MixActionKind::EnsureSend);
    CHECK(send);
    CHECK(send->dest_track_id == "track_d");
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::BalanceTracks;
    spec.amount = 0.6;
    rpos::MixPlan plan;
    CHECK(rpos::compile_mix(spec, tracks, &plan));
    CHECK(count_kind(plan, rpos::MixActionKind::SetVolume) == 3);
    const rpos::MixAction* guitar = nullptr;
    for (const rpos::MixAction& action : plan.actions) {
      if (action.kind == rpos::MixActionKind::SetVolume && action.track_id == "track_g") {
        guitar = &action;
      }
    }
    CHECK(guitar);
    CHECK(guitar->volume < 1.0);
  }

  {
    rpos::MixSpec spec;
    spec.intent = rpos::MixIntent::MoveBackward;
    spec.target = "synth pad";
    rpos::MixPlan plan;
    CHECK(!rpos::compile_mix(spec, tracks, &plan));
  }

  std::printf("mixing_tests: ok\n");
  return 0;
}
