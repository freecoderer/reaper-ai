#include "reaper/markers.h"

#include "reaper/ids.h"
#include "reaper/project.h"
#include "reaper/undo.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <cstdlib>
#include <cstring>

namespace rpos {
namespace {

void refresh_markers() {
  refresh_reaper_ui();
  if (UpdateTimeline) {
    UpdateTimeline();
  }
}

bool parse_index_id(const std::string& id, const char* prefix, int* out) {
  const std::size_t prefix_len = std::strlen(prefix);
  if (!out || id.size() <= prefix_len || id.compare(0, prefix_len, prefix) != 0) {
    return false;
  }
  const char* digits = id.c_str() + prefix_len;
  char* end = nullptr;
  const long value = std::strtol(digits, &end, 10);
  if (end == digits || *end != '\0' || value < 0 || value > 1000000) {
    return false;
  }
  *out = static_cast<int>(value);
  return true;
}

MarkerInfo marker_from_enum(int number, const char* name, double position) {
  MarkerInfo info;
  info.index = number;
  info.id = make_marker_id(number);
  info.name = name ? name : "";
  info.position_seconds = position;
  return info;
}

RegionInfo region_from_enum(int number, const char* name, double start, double end) {
  RegionInfo info;
  info.index = number;
  info.id = make_region_id(number);
  info.name = name ? name : "";
  info.start_seconds = start;
  info.end_seconds = end;
  return info;
}

}  // namespace

std::vector<MarkerInfo> list_markers() {
  std::vector<MarkerInfo> markers;
  if (!EnumProjectMarkers2) {
    return markers;
  }
  int idx = 0;
  bool is_region = false;
  double pos = 0.0;
  double region_end = 0.0;
  const char* name = nullptr;
  int number = 0;
  while ((idx = EnumProjectMarkers2(nullptr, idx, &is_region, &pos, &region_end, &name, &number))) {
    if (!is_region) {
      markers.push_back(marker_from_enum(number, name, pos));
    }
  }
  return markers;
}

std::vector<RegionInfo> list_regions() {
  std::vector<RegionInfo> regions;
  if (!EnumProjectMarkers2) {
    return regions;
  }
  int idx = 0;
  bool is_region = false;
  double pos = 0.0;
  double region_end = 0.0;
  const char* name = nullptr;
  int number = 0;
  while ((idx = EnumProjectMarkers2(nullptr, idx, &is_region, &pos, &region_end, &name, &number))) {
    if (is_region) {
      regions.push_back(region_from_enum(number, name, pos, region_end));
    }
  }
  return regions;
}

std::optional<MarkerInfo> find_marker(const std::string& marker_id) {
  int number = -1;
  if (!parse_index_id(marker_id, "marker_", &number)) {
    return std::nullopt;
  }
  for (const MarkerInfo& marker : list_markers()) {
    if (marker.index == number) {
      return marker;
    }
  }
  return std::nullopt;
}

std::optional<RegionInfo> find_region(const std::string& region_id) {
  int number = -1;
  if (!parse_index_id(region_id, "region_", &number)) {
    return std::nullopt;
  }
  for (const RegionInfo& region : list_regions()) {
    if (region.index == number) {
      return region;
    }
  }
  return std::nullopt;
}

std::optional<MarkerInfo> create_marker(const std::string& name, double position_seconds) {
  if (!AddProjectMarker) {
    return std::nullopt;
  }
  int index = -1;
  {
    UndoBlock undo("AI: Create marker", UNDO_STATE_MISCCFG);
    index = AddProjectMarker(nullptr, false, position_seconds, 0.0, name.c_str(), -1);
    refresh_markers();
  }
  if (index < 0) {
    return std::nullopt;
  }
  return find_marker(make_marker_id(index));
}

bool delete_marker(const std::string& marker_id) {
  int number = -1;
  if (!parse_index_id(marker_id, "marker_", &number) || !DeleteProjectMarker) {
    return false;
  }
  {
    UndoBlock undo("AI: Delete marker", UNDO_STATE_MISCCFG);
    if (!DeleteProjectMarker(nullptr, number, false)) {
      return false;
    }
    refresh_markers();
  }
  return true;
}

std::optional<RegionInfo> create_region(const std::string& name, double start_seconds, double end_seconds) {
  if (!AddProjectMarker) {
    return std::nullopt;
  }
  int index = -1;
  {
    UndoBlock undo("AI: Create region", UNDO_STATE_MISCCFG);
    index = AddProjectMarker(nullptr, true, start_seconds, end_seconds, name.c_str(), -1);
    refresh_markers();
  }
  if (index < 0) {
    return std::nullopt;
  }
  return find_region(make_region_id(index));
}

bool update_region(const std::string& region_id, const std::string& name, double start_seconds, double end_seconds) {
  int number = -1;
  if (!parse_index_id(region_id, "region_", &number) || !SetProjectMarker3 || !find_region(region_id)) {
    return false;
  }
  if (end_seconds <= start_seconds) {
    return false;
  }
  {
    UndoBlock undo("AI: Update region", UNDO_STATE_MISCCFG);
    if (!SetProjectMarker3(nullptr, number, true, start_seconds, end_seconds, name.c_str(), 0)) {
      return false;
    }
    refresh_markers();
  }
  return true;
}

bool delete_region(const std::string& region_id) {
  int number = -1;
  if (!parse_index_id(region_id, "region_", &number) || !DeleteProjectMarker) {
    return false;
  }
  {
    UndoBlock undo("AI: Delete region", UNDO_STATE_MISCCFG);
    if (!DeleteProjectMarker(nullptr, number, true)) {
      return false;
    }
    refresh_markers();
  }
  return true;
}

}  // namespace rpos
