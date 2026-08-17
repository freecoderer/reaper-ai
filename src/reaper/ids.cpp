#include "reaper/ids.h"

#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

namespace rpos {
namespace {

std::string format_guid_id(const char* prefix, const GUID* guid) {
  if (!guid || !guidToString) {
    return {};
  }
  char dest[64];
  dest[0] = '\0';
  guidToString(guid, dest);
  std::string raw(dest);
  if (!raw.empty() && raw.front() == '{') {
    raw.erase(raw.begin());
  }
  if (!raw.empty() && raw.back() == '}') {
    raw.pop_back();
  }
  std::transform(raw.begin(), raw.end(), raw.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  if (raw.empty()) {
    return {};
  }
  return std::string(prefix) + raw;
}

}  // namespace

std::string make_track_id(MediaTrack* track) {
  if (!track || !GetTrackGUID) {
    return {};
  }
  return format_guid_id("track_", GetTrackGUID(track));
}

std::string make_item_id(MediaItem* item) {
  if (!item || !GetSetMediaItemInfo) {
    return {};
  }
  GUID* guid = static_cast<GUID*>(GetSetMediaItemInfo(item, "GUID", nullptr));
  return format_guid_id("item_", guid);
}

std::string make_fx_id(MediaTrack* track, int fx_index) {
  if (!track || fx_index < 0 || !TrackFX_GetFXGUID) {
    return {};
  }
  return format_guid_id("fx_", TrackFX_GetFXGUID(track, fx_index));
}

std::string make_marker_id(int displayed_index) {
  return "marker_" + std::to_string(displayed_index);
}

std::string make_region_id(int displayed_index) {
  return "region_" + std::to_string(displayed_index);
}

std::string read_track_name(MediaTrack* track) {
  if (!track || !GetSetMediaTrackInfo_String) {
    return {};
  }
  char buf[1024];
  buf[0] = '\0';
  GetSetMediaTrackInfo_String(track, "P_NAME", buf, false);
  return std::string(buf);
}

bool write_track_name(MediaTrack* track, const std::string& name) {
  if (!track || !GetSetMediaTrackInfo_String) {
    return false;
  }
  std::string mutable_name = name;
  return GetSetMediaTrackInfo_String(track, "P_NAME", mutable_name.data(), true);
}

}  // namespace rpos
