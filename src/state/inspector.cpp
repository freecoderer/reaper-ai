#include "state/inspector.h"

#include "reaper/project.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

namespace rpos {

nlohmann::json inspect_project_state() {
  double bpm = 0.0;
  double bpi = 4.0;
  if (GetProjectTimeSignature2) {
    GetProjectTimeSignature2(nullptr, &bpm, &bpi);
  }

  int numerator = static_cast<int>(bpi);
  int denominator = 4;
  double tempo_ignored = 0.0;
  if (TimeMap_GetTimeSigAtTime) {
    TimeMap_GetTimeSigAtTime(nullptr, 0.0, &numerator, &denominator, &tempo_ignored);
  }
  if (numerator <= 0) {
    numerator = 4;
  }
  if (denominator <= 0) {
    denominator = 4;
  }

  nlohmann::json tracks = nlohmann::json::array();
  for (const TrackInfo& track : list_tracks()) {
    tracks.push_back({
        {"id", track.id},
        {"index", track.index},
        {"name", track.name},
    });
  }

  return {
      {"tempo", bpm},
      {"timeSignature", {{"numerator", numerator}, {"denominator", denominator}}},
      {"tracks", std::move(tracks)},
  };
}

}  // namespace rpos
