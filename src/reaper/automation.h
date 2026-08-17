#pragma once

class MediaTrack;
class TrackEnvelope;

#include "reaper/fx.h"
#include "production/automation.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct EnvelopePointInfo {
  double time_seconds = 0.0;
  double value = 0.0;
  int shape = 0;
};

struct EnvelopeInfo {
  std::string id;
  std::string kind;
  std::string track_id;
  std::string fx_id;
  int fx_index = -1;
  std::string fx_name;
  int param_index = -1;
  std::string param_name;
  std::vector<EnvelopePointInfo> points;
};

std::string make_fx_envelope_id(const std::string& fx_id, int param_index);

TrackEnvelope* get_fx_param_envelope(MediaTrack* track, int fx_index, int param_index, bool create);
bool arm_envelope(TrackEnvelope* envelope);
std::vector<EnvelopePointInfo> list_envelope_points(TrackEnvelope* envelope);
bool replace_envelope_points(TrackEnvelope* envelope, double start_seconds, double end_seconds,
                             const std::vector<EnvelopePointInfo>& points, bool replace);
std::optional<EnvelopeInfo> inspect_fx_param_envelope(MediaTrack* track, int fx_index, int param_index,
                                                      bool create);
std::vector<EnvelopeInfo> list_track_fx_envelopes(MediaTrack* track);
std::vector<EnvelopeInfo> list_track_fx_envelopes_by_id(const std::string& track_id);

}  // namespace rpos
