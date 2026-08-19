#include "reaper/sends.h"

#include "reaper/ids.h"
#include "reaper/project.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

namespace rpos {
namespace {

MediaTrack* send_dest(MediaTrack* src, int send_index) {
  if (!src) {
    return nullptr;
  }
  if (GetSetTrackSendInfo) {
    return static_cast<MediaTrack*>(GetSetTrackSendInfo(src, 0, send_index, "P_DESTTRACK", nullptr));
  }
  return nullptr;
}

}  // namespace

std::vector<SendInfo> list_track_sends(MediaTrack* track) {
  std::vector<SendInfo> sends;
  if (!track || !GetTrackNumSends) {
    return sends;
  }
  const int count = GetTrackNumSends(track, 0);
  sends.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    SendInfo info;
    info.index = i;
    MediaTrack* dest = send_dest(track, i);
    if (dest) {
      info.dest_track_id = make_track_id(dest);
      info.dest_name = read_track_name(dest);
    }
    if (GetTrackSendInfo_Value) {
      info.volume = GetTrackSendInfo_Value(track, 0, i, "D_VOL");
      info.pan = GetTrackSendInfo_Value(track, 0, i, "D_PAN");
      info.mute = GetTrackSendInfo_Value(track, 0, i, "B_MUTE") > 0.5;
      info.dest_channel = static_cast<int>(GetTrackSendInfo_Value(track, 0, i, "I_DSTCHAN"));
    }
    sends.push_back(info);
  }
  return sends;
}

std::vector<SendInfo> list_track_sends_by_id(const std::string& track_id) {
  return list_track_sends(find_track_by_id(track_id));
}

int find_send_to(MediaTrack* src, MediaTrack* dest) {
  if (!src || !dest) {
    return -1;
  }
  const std::vector<SendInfo> sends = list_track_sends(src);
  const std::string dest_id = make_track_id(dest);
  for (const SendInfo& send : sends) {
    if (send.dest_track_id == dest_id) {
      return send.index;
    }
  }
  return -1;
}

int ensure_track_send(MediaTrack* src, MediaTrack* dest, double volume) {
  if (!src || !dest || !CreateTrackSend || !SetTrackSendInfo_Value) {
    return -1;
  }
  int index = find_send_to(src, dest);
  if (index < 0) {
    index = CreateTrackSend(src, dest);
  }
  if (index < 0) {
    return -1;
  }
  SetTrackSendInfo_Value(src, 0, index, "D_VOL", volume);
  SetTrackSendInfo_Value(src, 0, index, "B_MUTE", 0.0);
  return index;
}

bool ensure_track_channels(MediaTrack* track, int channels) {
  if (!track || channels < 2 || !GetMediaTrackInfo_Value || !SetMediaTrackInfo_Value) {
    return false;
  }
  const double current = GetMediaTrackInfo_Value(track, "I_NCHAN");
  if (current + 0.5 >= static_cast<double>(channels)) {
    return true;
  }
  return SetMediaTrackInfo_Value(track, "I_NCHAN", static_cast<double>(channels)) != 0;
}

int find_send_to_channel(MediaTrack* src, MediaTrack* dest, int dest_channel) {
  if (!src || !dest || !GetTrackNumSends || !GetTrackSendInfo_Value) {
    return -1;
  }
  const std::string dest_id = make_track_id(dest);
  const int count = GetTrackNumSends(src, 0);
  for (int i = 0; i < count; ++i) {
    MediaTrack* found = send_dest(src, i);
    if (!found || make_track_id(found) != dest_id) {
      continue;
    }
    if (static_cast<int>(GetTrackSendInfo_Value(src, 0, i, "I_DSTCHAN")) == dest_channel) {
      return i;
    }
  }
  return -1;
}

int ensure_sidechain_send(MediaTrack* src, MediaTrack* dest, int dest_channel_offset) {
  if (!src || !dest || dest_channel_offset < 0 || !CreateTrackSend || !SetTrackSendInfo_Value) {
    return -1;
  }
  if (!ensure_track_channels(dest, dest_channel_offset + 2)) {
    return -1;
  }
  int index = find_send_to_channel(src, dest, dest_channel_offset);
  if (index < 0) {
    index = CreateTrackSend(src, dest);
  }
  if (index < 0) {
    return -1;
  }
  SetTrackSendInfo_Value(src, 0, index, "D_VOL", 1.0);
  SetTrackSendInfo_Value(src, 0, index, "B_MUTE", 0.0);
  SetTrackSendInfo_Value(src, 0, index, "I_SRCCHAN", 0.0);
  SetTrackSendInfo_Value(src, 0, index, "I_DSTCHAN", static_cast<double>(dest_channel_offset));
  return index;
}

}  // namespace rpos
