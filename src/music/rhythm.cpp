#include "music/rhythm.h"

namespace rpos {

RhythmPattern even_grid(int event_count, double total_qn) {
  RhythmPattern pattern;
  pattern.grid = "even";
  if (event_count <= 0 || total_qn <= 0.0) {
    return pattern;
  }
  const double length = total_qn / static_cast<double>(event_count);
  pattern.events.reserve(static_cast<std::size_t>(event_count));
  for (int i = 0; i < event_count; ++i) {
    RhythmEvent event;
    event.start_qn = static_cast<double>(i) * length;
    event.length_qn = length;
    event.velocity = 1.0;
    event.probability = 1.0;
    event.microtiming_qn = 0.0;
    pattern.events.push_back(event);
  }
  return pattern;
}

}  // namespace rpos
