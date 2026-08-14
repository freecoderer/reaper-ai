#pragma once

#include "commands/types.h"
#include "timeline/convert.h"

#include <optional>
#include <vector>

namespace rpos {

struct ResolvedTimeRange {
  double start_seconds = 0.0;
  double length_seconds = 0.0;
  double start_qn = 0.0;
  double length_qn = 0.0;
  MusicalPosition start;
  MusicalPosition end;
};

TimeSignature project_time_signature_at(double seconds);
double project_tempo_at(double seconds);
double project_seconds_to_qn(double seconds);
double project_qn_to_seconds(double qn);
MusicalPosition project_seconds_to_musical(double seconds);
double project_musical_to_seconds(const MusicalPosition& pos);
std::vector<double> project_beat_times(double start_seconds, double end_seconds);
std::optional<ResolvedTimeRange> resolve_time_range(const TimeSpec& spec);

}  // namespace rpos
