#pragma once

#include "music/representation.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rpos {

inline constexpr double kDefaultArrangementAmount = 0.6;
inline constexpr double kDefaultTransitionBars = 1.0;
inline constexpr int kArrangementHat = 42;
inline constexpr int kArrangementSnare = 38;
inline constexpr int kArrangementKick = 36;

enum class ArrangementTransform {
  IncreaseEnergy,
  DecreaseEnergy,
  DuplicateWithVariation,
  AddLayer,
  RemoveLayer,
  AddTransition,
};

struct ArrangementNote {
  int pitch = 60;
  int velocity = 96;
  int channel = 0;
  double start_qn = 0.0;
  double length_qn = 1.0;
  int source_index = -1;
};

struct ArrangementSpec {
  ArrangementTransform transform = ArrangementTransform::IncreaseEnergy;
  double amount = kDefaultArrangementAmount;
  std::string layer_role = "double";
  double transition_bars = kDefaultTransitionBars;
  double section_length_qn = 16.0;
  TimeSignature time_signature{4, 4};
};

struct ArrangementDelta {
  std::vector<std::pair<std::size_t, int>> velocity_updates;
  std::vector<std::size_t> delete_indices;
  std::vector<ArrangementNote> insert;
  std::vector<ArrangementNote> layer;
  std::vector<ArrangementNote> duplicate;
  std::vector<ArrangementNote> transition;
  double transition_length_qn = 0.0;
  std::string error;
};

std::string normalize_layer_role(const std::string& role);
std::optional<ArrangementTransform> arrangement_transform_from_name(const std::string& name);
const char* arrangement_transform_name(ArrangementTransform transform);
std::string arrangement_undo_label(ArrangementTransform transform);
std::string validate_arrangement_spec(const ArrangementSpec& spec);
bool compile_arrangement(const std::vector<ArrangementNote>& section_notes, const ArrangementSpec& spec,
                         ArrangementDelta* out);

}  // namespace rpos
