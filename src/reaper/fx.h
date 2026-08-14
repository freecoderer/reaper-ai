#pragma once

class MediaTrack;

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct FxInfo {
  int index = 0;
  std::string name;
  bool enabled = true;
};

std::vector<FxInfo> list_track_fx(MediaTrack* track);
std::vector<FxInfo> list_track_fx_by_id(const std::string& track_id);
bool fx_name_matches(const std::string& fx_name, const std::string& needle);
int find_track_fx_index(MediaTrack* track, const std::string& needle);
int ensure_track_fx(MediaTrack* track, const std::string& fx_name);
int ensure_track_eq(MediaTrack* track);
bool set_track_eq_band(MediaTrack* track, int fx_index, int band_type, int band_index, double freq_hz,
                       double gain_db, double q, bool enabled);
bool set_track_fx_param_by_name(MediaTrack* track, int fx_index, const std::string& needle, double value);

}  // namespace rpos
