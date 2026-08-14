#include "production/arrangement.h"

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

int count_pitch(const std::vector<rpos::ArrangementNote>& notes, int pitch) {
  int count = 0;
  for (const rpos::ArrangementNote& note : notes) {
    if (note.pitch == pitch) {
      ++count;
    }
  }
  return count;
}

rpos::ArrangementNote make_note(int pitch, int velocity, double start_qn, double length_qn = 1.0, int channel = 0) {
  rpos::ArrangementNote note;
  note.pitch = pitch;
  note.velocity = velocity;
  note.channel = channel;
  note.start_qn = start_qn;
  note.length_qn = length_qn;
  return note;
}

}  // namespace

int main() {
  CHECK(rpos::arrangement_transform_from_name("increase_energy").has_value());
  CHECK(rpos::arrangement_transform_from_name("bigger").has_value());
  CHECK(*rpos::arrangement_transform_from_name("duplicate") == rpos::ArrangementTransform::DuplicateWithVariation);
  CHECK(!rpos::arrangement_transform_from_name("compile_cpp"));
  CHECK(std::string(rpos::arrangement_transform_name(rpos::ArrangementTransform::IncreaseEnergy)) ==
        "increase_energy");
  CHECK(rpos::normalize_layer_role("octave") == "double");
  CHECK(rpos::normalize_layer_role("pads") == "pad");

  {
    rpos::ArrangementSpec spec;
    spec.amount = 0.0;
    CHECK(!rpos::validate_arrangement_spec(spec).empty());
  }

  const std::vector<rpos::ArrangementNote> section = {
      make_note(60, 80, 0.0),
      make_note(64, 80, 4.0),
      make_note(67, 80, 4.5, 0.5),
  };

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::IncreaseEnergy;
    spec.amount = 0.6;
    spec.section_length_qn = 8.0;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(section, spec, &delta));
    CHECK(delta.velocity_updates.size() == 3);
    CHECK(delta.velocity_updates[0].second > 80);
    CHECK(count_pitch(delta.insert, 72) >= 1);
    CHECK(count_pitch(delta.insert, 76) >= 1);
    for (const auto& update : delta.velocity_updates) {
      CHECK(update.first < section.size());
    }
  }

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::DecreaseEnergy;
    spec.amount = 0.6;
    spec.section_length_qn = 8.0;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(section, spec, &delta));
    CHECK(delta.velocity_updates.size() == 3);
    CHECK(delta.velocity_updates[0].second < 80);
    CHECK(!delta.delete_indices.empty());
  }

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::DuplicateWithVariation;
    spec.section_length_qn = 8.0;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(section, spec, &delta));
    CHECK(delta.duplicate.size() == 3);
    CHECK(delta.duplicate[0].pitch == 60);
    CHECK(delta.duplicate[0].velocity != 80);
  }

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::AddLayer;
    spec.layer_role = "double";
    spec.section_length_qn = 8.0;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(section, spec, &delta));
    CHECK(count_pitch(delta.layer, 72) >= 1);
    CHECK(count_pitch(delta.layer, 76) >= 1);
  }

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::AddLayer;
    spec.layer_role = "pad";
    spec.section_length_qn = 8.0;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(section, spec, &delta));
    CHECK(!delta.layer.empty());
    CHECK(delta.layer.front().length_qn > 0.2);
  }

  {
    std::vector<rpos::ArrangementNote> with_octave = section;
    with_octave.push_back(make_note(72, 60, 0.0));
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::RemoveLayer;
    spec.section_length_qn = 8.0;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(with_octave, spec, &delta));
    CHECK(!delta.delete_indices.empty());
  }

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::AddTransition;
    spec.transition_bars = 1.0;
    spec.section_length_qn = 8.0;
    spec.amount = 0.6;
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement({}, spec, &delta));
    CHECK(close(delta.transition_length_qn, 4.0, 0.01));
    CHECK(delta.transition.size() >= 4);
    CHECK(delta.transition.front().velocity <= delta.transition[delta.transition.size() - 2].velocity);
  }

  {
    rpos::ArrangementSpec spec;
    spec.transform = rpos::ArrangementTransform::IncreaseEnergy;
    spec.section_length_qn = 8.0;
    std::vector<rpos::ArrangementNote> drums = {make_note(36, 100, 0.0, 0.2, 9)};
    rpos::ArrangementDelta delta;
    CHECK(rpos::compile_arrangement(drums, spec, &delta));
    CHECK(count_pitch(delta.insert, 42) >= 1);
  }

  std::printf("arrangement_tests: ok\n");
  return 0;
}
