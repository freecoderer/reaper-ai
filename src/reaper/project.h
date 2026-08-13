#pragma once

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct TrackInfo {
  std::string id;
  int index = 0;
  std::string name;
};

std::optional<TrackInfo> insert_named_track(const std::string& name);
std::vector<TrackInfo> list_tracks();
std::optional<TrackInfo> inspect_track_at(int index);

}  // namespace rpos
