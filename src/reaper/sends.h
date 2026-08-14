#pragma once

class MediaTrack;

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct SendInfo {
  int index = 0;
  std::string dest_track_id;
  std::string dest_name;
  double volume = 1.0;
  double pan = 0.0;
  bool mute = false;
};

std::vector<SendInfo> list_track_sends(MediaTrack* track);
std::vector<SendInfo> list_track_sends_by_id(const std::string& track_id);
int find_send_to(MediaTrack* src, MediaTrack* dest);
int ensure_track_send(MediaTrack* src, MediaTrack* dest, double volume);

}  // namespace rpos
