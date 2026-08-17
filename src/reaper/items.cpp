#include "reaper/items.h"

#include "reaper/ids.h"
#include "reaper/project.h"
#include "reaper/undo.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <cctype>
#include <utility>
#include <vector>

namespace rpos {
namespace {

std::string classify_source_type(const char* type) {
  if (!type || !*type) {
    return "empty";
  }
  std::string lowered(type);
  for (char& ch : lowered) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  if (lowered.compare(0, 4, "midi") == 0) {
    return "midi";
  }
  return "audio";
}

ItemInfo inspect_media_item(MediaItem* item, const std::string& track_id) {
  ItemInfo info;
  info.track_id = track_id;
  info.id = make_item_id(item);
  info.type = "empty";
  if (GetMediaItemInfo_Value) {
    info.start_seconds = GetMediaItemInfo_Value(item, "D_POSITION");
    info.length_seconds = GetMediaItemInfo_Value(item, "D_LENGTH");
  }
  if (!GetActiveTake) {
    return info;
  }
  MediaItem_Take* take = GetActiveTake(item);
  if (!take) {
    return info;
  }
  if (GetTakeName) {
    const char* name = GetTakeName(take);
    if (name) {
      info.name = name;
    }
  }
  if (GetMediaItemTake_Source && GetMediaSourceType) {
    PCM_source* source = GetMediaItemTake_Source(take);
    if (source) {
      char typebuf[64];
      typebuf[0] = '\0';
      GetMediaSourceType(source, typebuf, static_cast<int>(sizeof(typebuf)));
      info.type = classify_source_type(typebuf);
    }
  }
  return info;
}

}  // namespace

std::vector<ItemInfo> list_track_items(const std::string& track_id) {
  std::vector<ItemInfo> items;
  MediaTrack* track = find_track_by_id(track_id, nullptr);
  if (!track || !CountTrackMediaItems || !GetTrackMediaItem) {
    return items;
  }
  const int count = CountTrackMediaItems(track);
  items.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    MediaItem* item = GetTrackMediaItem(track, i);
    if (!item) {
      continue;
    }
    ItemInfo info = inspect_media_item(item, track_id);
    if (!info.id.empty()) {
      items.push_back(std::move(info));
    }
  }
  return items;
}

std::optional<ItemInfo> find_item_info(const std::string& item_id) {
  MediaItem* item = find_item_by_id(item_id);
  if (!item || !CountTracks || !GetTrack) {
    return std::nullopt;
  }
  const int track_count = CountTracks(nullptr);
  for (int t = 0; t < track_count; ++t) {
    MediaTrack* track = GetTrack(nullptr, t);
    if (!track || !CountTrackMediaItems || !GetTrackMediaItem) {
      continue;
    }
    const int count = CountTrackMediaItems(track);
    for (int i = 0; i < count; ++i) {
      if (GetTrackMediaItem(track, i) == item) {
        return inspect_media_item(item, make_track_id(track));
      }
    }
  }
  return std::nullopt;
}

MediaItem* find_item_by_id(const std::string& item_id) {
  if (item_id.empty() || !CountTracks || !GetTrack || !CountTrackMediaItems || !GetTrackMediaItem) {
    return nullptr;
  }
  const int track_count = CountTracks(nullptr);
  for (int t = 0; t < track_count; ++t) {
    MediaTrack* track = GetTrack(nullptr, t);
    if (!track) {
      continue;
    }
    const int count = CountTrackMediaItems(track);
    for (int i = 0; i < count; ++i) {
      MediaItem* item = GetTrackMediaItem(track, i);
      if (item && make_item_id(item) == item_id) {
        return item;
      }
    }
  }
  return nullptr;
}

std::optional<ItemInfo> create_midi_item(const std::string& track_id, double start_seconds, double length_seconds) {
  MediaTrack* track = find_track_by_id(track_id, nullptr);
  if (!track || !CreateNewMIDIItemInProj) {
    return std::nullopt;
  }
  const double end_seconds = start_seconds + length_seconds;
  if (!undo_group_active() && CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  MediaItem* item = CreateNewMIDIItemInProj(track, start_seconds, end_seconds, nullptr);
  if (!item) {
    return std::nullopt;
  }
  if (UpdateItemInProject) {
    UpdateItemInProject(item);
  }
  refresh_reaper_ui();
  commit_item_undo("AI: Create MIDI item", item);
  ItemInfo info = inspect_media_item(item, track_id);
  if (info.id.empty()) {
    return std::nullopt;
  }
  return info;
}

bool select_only_item(const std::string& item_id) {
  MediaItem* item = find_item_by_id(item_id);
  if (!item || !SetMediaItemSelected) {
    return false;
  }
  if (SelectAllMediaItems) {
    SelectAllMediaItems(nullptr, false);
  }
  SetMediaItemSelected(item, true);
  refresh_reaper_ui();
  return true;
}

std::optional<ItemInfo> first_selected_item() {
  if (!CountSelectedMediaItems || !GetSelectedMediaItem) {
    return std::nullopt;
  }
  if (CountSelectedMediaItems(nullptr) < 1) {
    return std::nullopt;
  }
  MediaItem* item = GetSelectedMediaItem(nullptr, 0);
  if (!item) {
    return std::nullopt;
  }
  return find_item_info(make_item_id(item));
}

std::vector<ItemInfo> list_selected_items() {
  std::vector<ItemInfo> items;
  if (!CountSelectedMediaItems || !GetSelectedMediaItem) {
    return items;
  }
  const int count = CountSelectedMediaItems(nullptr);
  items.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    MediaItem* item = GetSelectedMediaItem(nullptr, i);
    if (!item) {
      continue;
    }
    if (auto info = find_item_info(make_item_id(item))) {
      items.push_back(*info);
    }
  }
  return items;
}

std::optional<ItemInfo> first_item_on_selected_track() {
  if (!CountSelectedTracks || !GetSelectedTrack) {
    return std::nullopt;
  }
  if (CountSelectedTracks(nullptr) < 1) {
    return std::nullopt;
  }
  MediaTrack* track = GetSelectedTrack(nullptr, 0);
  if (!track) {
    return std::nullopt;
  }
  const std::string track_id = make_track_id(track);
  const std::vector<ItemInfo> items = list_track_items(track_id);
  if (items.empty()) {
    return std::nullopt;
  }
  return items.front();
}

bool delete_item(const std::string& item_id) {
  auto info = find_item_info(item_id);
  MediaItem* item = find_item_by_id(item_id);
  if (!info || !item || !DeleteTrackMediaItem) {
    return false;
  }
  MediaTrack* track = find_track_by_id(info->track_id, nullptr);
  if (!track) {
    return false;
  }
  if (!undo_group_active() && CSurf_FlushUndo) {
    CSurf_FlushUndo(true);
  }
  if (!DeleteTrackMediaItem(track, item)) {
    return false;
  }
  refresh_reaper_ui();
  commit_undo("AI: Delete item", 4);
  return true;
}

}  // namespace rpos
