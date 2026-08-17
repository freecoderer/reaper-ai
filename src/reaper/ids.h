#pragma once

class MediaItem;
class MediaTrack;

#include <string>

namespace rpos {

std::string make_track_id(MediaTrack* track);
std::string make_item_id(MediaItem* item);
std::string make_fx_id(MediaTrack* track, int fx_index);
std::string make_marker_id(int displayed_index);
std::string make_region_id(int displayed_index);
std::string read_track_name(MediaTrack* track);
bool write_track_name(MediaTrack* track, const std::string& name);

}  // namespace rpos
