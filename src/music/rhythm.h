#pragma once

#include <string>
#include <vector>

namespace rpos {

struct RhythmEvent {
  double start_qn = 0.0;
  double length_qn = 1.0;
  double velocity = 1.0;
  double probability = 1.0;
  double microtiming_qn = 0.0;
};

struct RhythmPattern {
  std::string grid = "even";
  std::vector<RhythmEvent> events;
  double swing = 0.0;
};

RhythmPattern even_grid(int event_count, double total_qn);

}  // namespace rpos
