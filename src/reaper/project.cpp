#include "reaper/project.h"

#include "reaper/ids.h"
#include "reaper/undo.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#ifndef UNDO_STATE_MISCCFG
#define UNDO_STATE_MISCCFG 8
#endif

namespace rpos {

void refresh_reaper_ui() {
  if (TrackList_AdjustWindows) {
    TrackList_AdjustWindows(false);
  }
  if (UpdateArrange) {
    UpdateArrange();
  }
}

double project_length_seconds() {
  if (!GetProjectLength) {
    return 0.0;
  }
  return GetProjectLength(nullptr);
}

namespace {

void fill_track_info(TrackInfo& info, MediaTrack* track, int index) {
  info.index = index;
  info.id = make_track_id(track);
  info.name = read_track_name(track);
  if (GetMediaTrackInfo_Value) {
    info.volume = GetMediaTrackInfo_Value(track, "D_VOL");
    info.pan = GetMediaTrackInfo_Value(track, "D_PAN");
    info.mute = GetMediaTrackInfo_Value(track, "B_MUTE") > 0.5;
    info.solo = GetMediaTrackInfo_Value(track, "I_SOLO") > 0.5;
  }
  if (Track_GetPeakInfo) {
    info.peak_l = Track_GetPeakInfo(track, 0);
    info.peak_r = Track_GetPeakInfo(track, 1);
  }
}

}  // namespace

MediaTrack* find_track_by_id(const std::string& track_id, int* index_out) {
  if (!CountTracks || !GetTrack || track_id.empty()) {
    return nullptr;
  }
  const int count = CountTracks(nullptr);
  for (int i = 0; i < count; ++i) {
    MediaTrack* track = GetTrack(nullptr, i);
    if (track && make_track_id(track) == track_id) {
      if (index_out) {
        *index_out = i;
      }
      return track;
    }
  }
  return nullptr;
}

std::optional<TrackInfo> inspect_track_at(int index) {
  if (!GetTrack) {
    return std::nullopt;
  }
  MediaTrack* track = GetTrack(nullptr, index);
  if (!track) {
    return std::nullopt;
  }
  TrackInfo info;
  fill_track_info(info, track, index);
  if (info.id.empty()) {
    return std::nullopt;
  }
  return info;
}

std::optional<TrackInfo> find_track_info(const std::string& track_id) {
  int index = -1;
  MediaTrack* track = find_track_by_id(track_id, &index);
  if (!track) {
    return std::nullopt;
  }
  TrackInfo info;
  fill_track_info(info, track, index);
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

std::vector<TrackInfo> list_selected_tracks() {
  std::vector<TrackInfo> tracks;
  if (!CountSelectedTracks || !GetSelectedTrack) {
    return tracks;
  }
  const int count = CountSelectedTracks(nullptr);
  tracks.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    MediaTrack* track = GetSelectedTrack(nullptr, i);
    if (!track) {
      continue;
    }
    int index = -1;
    if (CountTracks && GetTrack) {
      const int total = CountTracks(nullptr);
      for (int t = 0; t < total; ++t) {
        if (GetTrack(nullptr, t) == track) {
          index = t;
          break;
        }
      }
    }
    TrackInfo info;
    fill_track_info(info, track, index);
    tracks.push_back(info);
  }
  return tracks;
}

std::optional<TrackInfo> insert_named_track(const std::string& name) {
  if (!CountTracks || !InsertTrackAtIndex || !GetTrack) {
    return std::nullopt;
  }

  const int index = CountTracks(nullptr);
  {
    UndoBlock undo("AI: Create track", UNDO_STATE_TRACKCFG);
    InsertTrackAtIndex(index, true);
    MediaTrack* track = GetTrack(nullptr, index);
    if (!track) {
      return std::nullopt;
    }
    write_track_name(track, name);
    refresh_reaper_ui();
  }

  return inspect_track_at(index);
}

std::optional<TrackInfo> rename_track(const std::string& track_id, const std::string& name) {
  int index = -1;
  MediaTrack* track = find_track_by_id(track_id, &index);
  if (!track) {
    return std::nullopt;
  }
  {
    UndoBlock undo("AI: Rename track", UNDO_STATE_TRACKCFG);
    write_track_name(track, name);
    refresh_reaper_ui();
  }
  return inspect_track_at(index);
}

bool delete_track(const std::string& track_id) {
  MediaTrack* track = find_track_by_id(track_id, nullptr);
  if (!track || !DeleteTrack) {
    return false;
  }
  {
    UndoBlock undo("AI: Delete track", UNDO_STATE_TRACKCFG);
    DeleteTrack(track);
    refresh_reaper_ui();
  }
  return true;
}

std::optional<TrackInfo> set_track_volume(const std::string& track_id, double volume) {
  int index = -1;
  MediaTrack* track = find_track_by_id(track_id, &index);
  if (!track || !SetMediaTrackInfo_Value) {
    return std::nullopt;
  }
  {
    UndoBlock undo("AI: Set track volume", UNDO_STATE_TRACKCFG);
    if (!SetMediaTrackInfo_Value(track, "D_VOL", volume)) {
      return std::nullopt;
    }
    refresh_reaper_ui();
  }
  return inspect_track_at(index);
}

std::optional<TrackInfo> set_track_pan(const std::string& track_id, double pan) {
  int index = -1;
  MediaTrack* track = find_track_by_id(track_id, &index);
  if (!track || !SetMediaTrackInfo_Value) {
    return std::nullopt;
  }
  {
    UndoBlock undo("AI: Set track pan", UNDO_STATE_TRACKCFG);
    if (!SetMediaTrackInfo_Value(track, "D_PAN", pan)) {
      return std::nullopt;
    }
    refresh_reaper_ui();
  }
  return inspect_track_at(index);
}

std::optional<double> set_master_volume(double volume) {
  if (!GetMasterTrack || !SetMediaTrackInfo_Value) {
    return std::nullopt;
  }
  MediaTrack* track = GetMasterTrack(nullptr);
  if (!track) {
    return std::nullopt;
  }
  {
    UndoBlock undo("AI: Set master volume", UNDO_STATE_TRACKCFG);
    if (!SetMediaTrackInfo_Value(track, "D_VOL", volume)) {
      return std::nullopt;
    }
    refresh_reaper_ui();
  }
  return inspect_master().volume;
}

TransportInfo inspect_transport() {
  TransportInfo info;
  if (!GetPlayState) {
    return info;
  }
  const int state = GetPlayState();
  info.playing = (state & 1) != 0;
  info.paused = (state & 2) != 0;
  info.recording = (state & 4) != 0;
  return info;
}

MasterInfo inspect_master() {
  MasterInfo info;
  if (!GetMasterTrack) {
    return info;
  }
  MediaTrack* track = GetMasterTrack(nullptr);
  if (!track) {
    return info;
  }
  if (GetMediaTrackInfo_Value) {
    info.volume = GetMediaTrackInfo_Value(track, "D_VOL");
    info.mute = GetMediaTrackInfo_Value(track, "B_MUTE") > 0.5;
  }
  if (Track_GetPeakInfo) {
    info.peak_l = Track_GetPeakInfo(track, 0);
    info.peak_r = Track_GetPeakInfo(track, 1);
  }
  return info;
}

void transport_play(std::optional<double> start_seconds) {
  if (start_seconds.has_value() && SetEditCurPos) {
    SetEditCurPos(*start_seconds, true, false);
  }
  if (OnPlayButton) {
    OnPlayButton();
  }
}

void transport_stop() {
  if (OnStopButton) {
    OnStopButton();
  }
}

std::optional<double> set_project_tempo(double bpm) {
  if (!SetCurrentBPM && !CSurf_OnTempoChange) {
    return std::nullopt;
  }
  {
    UndoBlock undo("AI: Set tempo", UNDO_STATE_MISCCFG);
    if (SetCurrentBPM) {
      SetCurrentBPM(nullptr, bpm, false);
    } else {
      CSurf_OnTempoChange(bpm);
    }
    if (UpdateTimeline) {
      UpdateTimeline();
    }
    refresh_reaper_ui();
  }

  double out = bpm;
  double bpi = 4.0;
  if (GetProjectTimeSignature2) {
    GetProjectTimeSignature2(nullptr, &out, &bpi);
  }
  return out;
}

}  // namespace rpos
