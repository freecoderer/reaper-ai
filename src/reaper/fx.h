#pragma once

class MediaTrack;

#include "plugins/capabilities.h"

#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr int kMaxInstalledPlugins = 4096;

struct FxParamInfo {
  int index = 0;
  std::string name;
  std::string ident;
  double value = 0.0;
  double min = 0.0;
  double max = 1.0;
  std::string formatted;
  bool automatable = true;
};

struct FxInfo {
  std::string id;
  int index = 0;
  std::string name;
  std::string ident;
  std::string plugin_id;
  std::string type;
  std::string vendor;
  bool enabled = true;
};

std::vector<FxInfo> list_track_fx(MediaTrack* track);
std::vector<FxInfo> list_track_fx_by_id(const std::string& track_id);
std::vector<FxInfo> list_master_fx();
std::optional<FxInfo> inspect_track_fx(MediaTrack* track, int index);
std::optional<FxInfo> find_track_fx(MediaTrack* track, const std::string& fx_id, const std::optional<int>& index);
bool fx_name_matches(const std::string& fx_name, const std::string& needle);
int find_track_fx_index(MediaTrack* track, const std::string& needle);
int ensure_track_fx(MediaTrack* track, const std::string& fx_name);
int ensure_track_eq(MediaTrack* track);
bool set_track_eq_band(MediaTrack* track, int fx_index, int band_type, int band_index, double freq_hz,
                       double gain_db, double q, bool enabled);
bool set_track_fx_param_by_name(MediaTrack* track, int fx_index, const std::string& needle, double value);

std::vector<PluginDescription> list_installed_plugins(const std::string& query, int limit);
std::optional<PluginDescription> find_installed_plugin(const std::string& plugin_id, const std::string& ident,
                                                       const std::string& name);
std::optional<FxInfo> insert_track_fx(const std::string& track_id, const std::string& add_name,
                                      const std::optional<int>& index);
int copy_track_fx_chain(const std::string& source_track_id, const std::string& dest_track_id);
bool remove_track_fx(const std::string& track_id, int fx_index);
bool set_track_fx_enabled(const std::string& track_id, int fx_index, bool enabled);
std::vector<FxParamInfo> list_track_fx_params(MediaTrack* track, int fx_index);
std::optional<FxParamInfo> inspect_track_fx_param(MediaTrack* track, int fx_index, int param_index);
std::optional<FxParamInfo> find_track_fx_param(MediaTrack* track, int fx_index, const std::optional<int>& param_index,
                                               const std::string& param_name);
std::optional<FxParamInfo> set_track_fx_param(MediaTrack* track, int fx_index, int param_index, double value);

}  // namespace rpos
