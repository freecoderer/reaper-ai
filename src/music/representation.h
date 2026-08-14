#pragma once

#include "timeline/convert.h"

#include <string>
#include <vector>

namespace rpos {

struct Note {
  int pitch = 60;
  int velocity = 96;
  int channel = 0;
  double start_qn = 0.0;
  double length_qn = 1.0;
  std::string articulation;
};

struct Phrase {
  MusicalPosition start;
  double length_bars = 0.0;
  std::string motif;
  double energy = 0.5;
  std::string variation_source;
};

struct MusicalSection {
  std::string type = "custom";
  MusicalPosition start;
  double length_bars = 0.0;
  double energy = 0.5;
  std::vector<std::string> harmony;
  std::vector<std::string> instrumentation;
};

}  // namespace rpos
