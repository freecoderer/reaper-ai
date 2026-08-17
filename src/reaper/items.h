#pragma once

class MediaItem;
class MediaTrack;

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct ItemInfo {
  std::string id;
  std::string track_id;
  std::string name;
  std::string type;
  double start_seconds = 0.0;
  double length_seconds = 0.0;
};

std::optional<ItemInfo> create_midi_item(const std::string& track_id, double start_seconds, double length_seconds);
std::vector<ItemInfo> list_track_items(const std::string& track_id);
std::optional<ItemInfo> find_item_info(const std::string& item_id);
MediaItem* find_item_by_id(const std::string& item_id);
bool select_only_item(const std::string& item_id);
std::optional<ItemInfo> first_selected_item();
std::vector<ItemInfo> list_selected_items();
std::optional<ItemInfo> first_item_on_selected_track();
bool delete_item(const std::string& item_id);

}  // namespace rpos
