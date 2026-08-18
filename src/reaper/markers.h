#pragma once

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct MarkerInfo {
  std::string id;
  int index = 0;
  std::string name;
  double position_seconds = 0.0;
};

struct RegionInfo {
  std::string id;
  int index = 0;
  std::string name;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
};

std::optional<MarkerInfo> create_marker(const std::string& name, double position_seconds);
bool delete_marker(const std::string& marker_id);
std::optional<MarkerInfo> find_marker(const std::string& marker_id);
std::vector<MarkerInfo> list_markers();

std::optional<RegionInfo> create_region(const std::string& name, double start_seconds, double end_seconds);
bool update_region(const std::string& region_id, const std::string& name, double start_seconds, double end_seconds);
bool delete_region(const std::string& region_id);
std::optional<RegionInfo> find_region(const std::string& region_id);
std::vector<RegionInfo> list_regions();

}  // namespace rpos
