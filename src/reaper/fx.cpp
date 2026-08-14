#include "reaper/fx.h"

#include "production/mixing.h"
#include "reaper/ids.h"
#include "reaper/project.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace rpos {
namespace {

std::string fx_name_at(MediaTrack* track, int index) {
  if (!track || !TrackFX_GetFXName) {
    return {};
  }
  char buf[512];
  buf[0] = '\0';
  if (!TrackFX_GetFXName(track, index, buf, static_cast<int>(sizeof(buf)))) {
    return {};
  }
  return std::string(buf);
}

}  // namespace

bool fx_name_matches(const std::string& fx_name, const std::string& needle) {
  if (needle.empty()) {
    return false;
  }
  return ascii_lower(fx_name).find(ascii_lower(needle)) != std::string::npos;
}

std::vector<FxInfo> list_track_fx(MediaTrack* track) {
  std::vector<FxInfo> fx;
  if (!track || !TrackFX_GetCount) {
    return fx;
  }
  const int count = TrackFX_GetCount(track);
  fx.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    FxInfo info;
    info.index = i;
    info.name = fx_name_at(track, i);
    info.enabled = TrackFX_GetEnabled ? TrackFX_GetEnabled(track, i) : true;
    fx.push_back(info);
  }
  return fx;
}

std::vector<FxInfo> list_track_fx_by_id(const std::string& track_id) {
  return list_track_fx(find_track_by_id(track_id));
}

int find_track_fx_index(MediaTrack* track, const std::string& needle) {
  const std::vector<FxInfo> fx = list_track_fx(track);
  for (const FxInfo& item : fx) {
    if (fx_name_matches(item.name, needle)) {
      return item.index;
    }
  }
  return -1;
}

int ensure_track_fx(MediaTrack* track, const std::string& fx_name) {
  if (!track || fx_name.empty()) {
    return -1;
  }
  const int existing = find_track_fx_index(track, fx_name);
  if (existing >= 0) {
    return existing;
  }
  if (!TrackFX_AddByName) {
    return -1;
  }
  const int added = TrackFX_AddByName(track, fx_name.c_str(), false, 1);
  if (added >= 0) {
    return added;
  }
  return TrackFX_AddByName(track, fx_name.c_str(), false, -1);
}

int ensure_track_eq(MediaTrack* track) {
  if (!track) {
    return -1;
  }
  if (TrackFX_GetEQ) {
    const int index = TrackFX_GetEQ(track, true);
    if (index >= 0) {
      return index;
    }
  }
  return ensure_track_fx(track, "ReaEQ");
}

bool set_track_eq_band(MediaTrack* track, int fx_index, int band_type, int band_index, double freq_hz,
                       double gain_db, double q, bool enabled) {
  if (!track || fx_index < 0 || !TrackFX_SetEQParam) {
    return false;
  }
  bool ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 3, enabled ? 1.0 : 0.0, false);
  ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 0, freq_hz, false) && ok;
  ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 1, gain_db, false) && ok;
  ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 2, q, false) && ok;
  return ok;
}

bool set_track_fx_param_by_name(MediaTrack* track, int fx_index, const std::string& needle, double value) {
  if (!track || fx_index < 0 || needle.empty() || !TrackFX_GetNumParams || !TrackFX_GetParamName ||
      !TrackFX_GetParam || !TrackFX_SetParam) {
    return false;
  }
  const std::string want = ascii_lower(needle);
  const int count = TrackFX_GetNumParams(track, fx_index);
  int best = -1;
  for (int i = 0; i < count; ++i) {
    char buf[256];
    buf[0] = '\0';
    if (!TrackFX_GetParamName(track, fx_index, i, buf, static_cast<int>(sizeof(buf)))) {
      continue;
    }
    const std::string name = ascii_lower(buf);
    if (name == want) {
      best = i;
      break;
    }
    if (best < 0 && name.find(want) != std::string::npos) {
      best = i;
    }
  }
  if (best < 0) {
    return false;
  }
  double min_v = 0.0;
  double max_v = 1.0;
  TrackFX_GetParam(track, fx_index, best, &min_v, &max_v);
  const double clamped = std::min(max_v, std::max(min_v, value));
  return TrackFX_SetParam(track, fx_index, best, clamped);
}

}  // namespace rpos
