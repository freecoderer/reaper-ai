#pragma once

class MediaTrack;

#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct TrackInfo {
  std::string id;
  int index = 0;
  std::string name;
  double volume = 1.0;
  double pan = 0.0;
  bool mute = false;
  bool solo = false;
  double peak_l = 0.0;
  double peak_r = 0.0;
};

struct MasterInfo {
  double volume = 1.0;
  bool mute = false;
  double peak_l = 0.0;
  double peak_r = 0.0;
};

struct TransportInfo {
  bool playing = false;
  bool paused = false;
  bool recording = false;
};

std::optional<TrackInfo> insert_named_track(const std::string& name);
std::optional<TrackInfo> rename_track(const std::string& track_id, const std::string& name);
bool delete_track(const std::string& track_id);
std::optional<TrackInfo> set_track_volume(const std::string& track_id, double volume);
std::optional<TrackInfo> set_track_pan(const std::string& track_id, double pan);
std::optional<double> set_master_volume(double volume);
std::vector<TrackInfo> list_tracks();
std::vector<TrackInfo> list_selected_tracks();
std::optional<TrackInfo> inspect_track_at(int index);
std::optional<TrackInfo> find_track_info(const std::string& track_id);
MediaTrack* find_track_by_id(const std::string& track_id, int* index_out = nullptr);
void refresh_reaper_ui();
double project_length_seconds();
TransportInfo inspect_transport();
MasterInfo inspect_master();
void transport_play(std::optional<double> start_seconds = std::nullopt);
void transport_stop();
std::optional<double> set_project_tempo(double bpm);

}  // namespace rpos
