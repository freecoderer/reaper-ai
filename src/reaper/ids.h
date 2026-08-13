#pragma once

class MediaTrack;

#include <string>

namespace rpos {

std::string make_track_id(MediaTrack* track);
std::string read_track_name(MediaTrack* track);
bool write_track_name(MediaTrack* track, const std::string& name);

}  // namespace rpos
