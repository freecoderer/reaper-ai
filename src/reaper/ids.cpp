#include "reaper/ids.h"

#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace rpos {

std::string make_track_id(MediaTrack* track) {
  if (!track || !GetTrackGUID || !guidToString) {
    return {};
  }
  GUID* guid = GetTrackGUID(track);
  if (!guid) {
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
  return "track_" + raw;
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
