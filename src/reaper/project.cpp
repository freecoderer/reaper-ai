#include "reaper/project.h"

#include "reaper/ids.h"
#include "reaper/undo.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

namespace rpos {

std::optional<TrackInfo> inspect_track_at(int index) {
  if (!GetTrack) {
    return std::nullopt;
  }
  MediaTrack* track = GetTrack(nullptr, index);
  if (!track) {
    return std::nullopt;
  }
  TrackInfo info;
  info.index = index;
  info.id = make_track_id(track);
  info.name = read_track_name(track);
  if (info.id.empty()) {
    return std::nullopt;
  }
  return info;
}

std::vector<TrackInfo> list_tracks() {
  std::vector<TrackInfo> tracks;
  if (!CountTracks) {
    return tracks;
  }
  const int count = CountTracks(nullptr);
  tracks.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    if (auto info = inspect_track_at(i)) {
      tracks.push_back(*info);
    }
  }
  return tracks;
}

std::optional<TrackInfo> insert_named_track(const std::string& name) {
  if (!CountTracks || !InsertTrackAtIndex || !GetTrack) {
    return std::nullopt;
  }

  const int index = CountTracks(nullptr);
  {
    UndoBlock undo("AI: Create track");
    InsertTrackAtIndex(index, true);
    MediaTrack* track = GetTrack(nullptr, index);
    if (!track) {
      return std::nullopt;
    }
    write_track_name(track, name);
    if (TrackList_AdjustWindows) {
      TrackList_AdjustWindows(false);
    }
    if (UpdateArrange) {
      UpdateArrange();
    }
  }

  return inspect_track_at(index);
}

}  // namespace rpos
