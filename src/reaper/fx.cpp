#include "reaper/fx.h"

#include "music/pitch.h"
#include "plugins/capabilities.h"
#include "reaper/ids.h"
#include "reaper/project.h"
#include "reaper/undo.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#ifndef UNDO_STATE_ALL
#define UNDO_STATE_ALL -1
#endif

namespace rpos {
namespace {

constexpr int kMaxEnumPlugins = 8192;
constexpr int kMaxFxParams = 4096;

std::string named_fx_parm(MediaTrack* track, int fx_index, const char* parm) {
  if (!track || fx_index < 0 || !parm || !TrackFX_GetNamedConfigParm) {
    return {};
  }
  char buf[1024];
  buf[0] = '\0';
  if (!TrackFX_GetNamedConfigParm(track, fx_index, parm, buf, static_cast<int>(sizeof(buf)))) {
    return {};
  }
  return std::string(buf);
}

std::string fx_name_at(MediaTrack* track, int index) {
  if (!track || !TrackFX_GetFXName) {
    return {};
  }
  char buf[512];
  buf[0] = '\0';
  if (!TrackFX_GetFXName(track, index, buf, static_cast<int>(sizeof(buf)))) {
    return {};
  }
  return std::string(buf);
}

FxInfo fill_fx_info(MediaTrack* track, int index) {
  FxInfo info;
  info.index = index;
  info.name = fx_name_at(track, index);
  info.enabled = TrackFX_GetEnabled ? TrackFX_GetEnabled(track, index) : true;
  info.ident = named_fx_parm(track, index, "fx_ident");
  const PluginDescription described = describe_plugin(info.name, info.ident);
  info.plugin_id = described.plugin_id;
  info.type = described.type;
  if (info.type == "unknown") {
    const std::string fx_type = named_fx_parm(track, index, "fx_type");
    if (!fx_type.empty()) {
      info.type = plugin_type_from_label(fx_type + ": ", fx_type);
    }
  }
  info.vendor = described.vendor;
  info.id = make_fx_id(track, index);
  return info;
}

int find_param_index(MediaTrack* track, int fx_index, const std::string& needle) {
  if (!track || fx_index < 0 || needle.empty() || !TrackFX_GetNumParams || !TrackFX_GetParamName) {
    return -1;
  }
  const std::string want = ascii_lower(needle);
  const int count = TrackFX_GetNumParams(track, fx_index);
  int best = -1;
  for (int i = 0; i < count && i < kMaxFxParams; ++i) {
    char buf[256];
    buf[0] = '\0';
    if (!TrackFX_GetParamName(track, fx_index, i, buf, static_cast<int>(sizeof(buf)))) {
      continue;
    }
    const std::string name = ascii_lower(buf);
    if (name == want) {
      return i;
    }
    if (best < 0 && name.find(want) != std::string::npos) {
      best = i;
    }
  }
  return best;
}

}  // namespace

bool fx_name_matches(const std::string& fx_name, const std::string& needle) {
  if (needle.empty()) {
    return false;
  }
  return ascii_lower(fx_name).find(ascii_lower(needle)) != std::string::npos;
}

std::optional<FxInfo> inspect_track_fx(MediaTrack* track, int index) {
  if (!track || index < 0 || !TrackFX_GetCount) {
    return std::nullopt;
  }
  if (index >= TrackFX_GetCount(track)) {
    return std::nullopt;
  }
  FxInfo info = fill_fx_info(track, index);
  if (info.id.empty() && info.name.empty()) {
    return std::nullopt;
  }
  return info;
}

std::vector<FxInfo> list_track_fx(MediaTrack* track) {
  std::vector<FxInfo> fx;
  if (!track || !TrackFX_GetCount) {
    return fx;
  }
  const int count = TrackFX_GetCount(track);
  fx.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    fx.push_back(fill_fx_info(track, i));
  }
  return fx;
}

std::vector<FxInfo> list_track_fx_by_id(const std::string& track_id) {
  return list_track_fx(find_track_by_id(track_id));
}

std::vector<FxInfo> list_master_fx() {
  if (!GetMasterTrack) {
    return {};
  }
  return list_track_fx(GetMasterTrack(nullptr));
}

std::optional<FxInfo> find_track_fx(MediaTrack* track, const std::string& fx_id,
                                    const std::optional<int>& index) {
  if (!track) {
    return std::nullopt;
  }
  if (!fx_id.empty()) {
    for (const FxInfo& item : list_track_fx(track)) {
      if (item.id == fx_id) {
        return item;
      }
    }
    return std::nullopt;
  }
  if (!index.has_value()) {
    return std::nullopt;
  }
  return inspect_track_fx(track, *index);
}

int find_track_fx_index(MediaTrack* track, const std::string& needle) {
  const std::vector<FxInfo> fx = list_track_fx(track);
  for (const FxInfo& item : fx) {
    if (fx_name_matches(item.name, needle)) {
      return item.index;
    }
  }
  return -1;
}

int ensure_track_fx(MediaTrack* track, const std::string& fx_name) {
  if (!track || fx_name.empty()) {
    return -1;
  }
  const int existing = find_track_fx_index(track, fx_name);
  if (existing >= 0) {
    return existing;
  }
  if (!TrackFX_AddByName) {
    return -1;
  }
  const int added = TrackFX_AddByName(track, fx_name.c_str(), false, 1);
  if (added >= 0) {
    return added;
  }
  return TrackFX_AddByName(track, fx_name.c_str(), false, -1);
}

int ensure_track_eq(MediaTrack* track) {
  if (!track) {
    return -1;
  }
  if (TrackFX_GetEQ) {
    const int index = TrackFX_GetEQ(track, true);
    if (index >= 0) {
      return index;
    }
  }
  return ensure_track_fx(track, "ReaEQ");
}

bool set_track_eq_band(MediaTrack* track, int fx_index, int band_type, int band_index, double freq_hz,
                       double gain_db, double q, bool enabled) {
  if (!track || fx_index < 0 || !TrackFX_SetEQParam) {
    return false;
  }
  bool ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 3, enabled ? 1.0 : 0.0, false);
  ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 0, freq_hz, false) && ok;
  ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 1, gain_db, false) && ok;
  ok = TrackFX_SetEQParam(track, fx_index, band_type, band_index, 2, q, false) && ok;
  return ok;
}

bool set_track_fx_param_by_name(MediaTrack* track, int fx_index, const std::string& needle, double value) {
  const int param = find_param_index(track, fx_index, needle);
  return param >= 0 && set_track_fx_param(track, fx_index, param, value).has_value();
}

std::vector<PluginDescription> list_installed_plugins(const std::string& query, int limit) {
  std::vector<PluginDescription> plugins;
  if (!EnumInstalledFX) {
    return plugins;
  }
  const int cap = limit > 0 ? (std::min)(limit, kMaxInstalledPlugins) : kMaxInstalledPlugins;
  plugins.reserve(static_cast<std::size_t>((std::min)(cap, 256)));
  for (int i = 0; i < kMaxEnumPlugins; ++i) {
    const char* name = nullptr;
    const char* ident = nullptr;
    if (!EnumInstalledFX(i, &name, &ident)) {
      break;
    }
    PluginDescription info = describe_plugin(name ? name : "", ident ? ident : "");
    if (!plugin_matches_query(info, query)) {
      continue;
    }
    plugins.push_back(std::move(info));
    if (static_cast<int>(plugins.size()) >= cap) {
      break;
    }
  }
  return plugins;
}

std::optional<PluginDescription> find_installed_plugin(const std::string& plugin_id, const std::string& ident,
                                                       const std::string& name) {
  if (!EnumInstalledFX) {
    return std::nullopt;
  }
  const std::string want_id = plugin_id;
  const std::string want_ident = ident;
  const std::string want_name = ascii_lower(name);
  std::optional<PluginDescription> name_match;
  for (int i = 0; i < kMaxEnumPlugins; ++i) {
    const char* fx_name = nullptr;
    const char* fx_ident = nullptr;
    if (!EnumInstalledFX(i, &fx_name, &fx_ident)) {
      break;
    }
    PluginDescription info = describe_plugin(fx_name ? fx_name : "", fx_ident ? fx_ident : "");
    if (!want_id.empty() && info.plugin_id == want_id) {
      return info;
    }
    if (!want_ident.empty() && info.ident == want_ident) {
      return info;
    }
    if (!want_name.empty() && !name_match) {
      if (ascii_lower(info.name) == want_name || ascii_lower(info.short_name) == want_name ||
          ascii_lower(info.ident) == want_name ||
          ascii_lower(info.name).find(want_name) != std::string::npos ||
          ascii_lower(info.short_name).find(want_name) != std::string::npos) {
        name_match = info;
      }
    }
  }
  if (!want_id.empty() || !want_ident.empty()) {
    return std::nullopt;
  }
  return name_match;
}

std::optional<FxInfo> insert_track_fx(const std::string& track_id, const std::string& add_name,
                                      const std::optional<int>& index) {
  MediaTrack* track = find_track_by_id(track_id);
  if (!track || add_name.empty() || !TrackFX_AddByName) {
    return std::nullopt;
  }
  int instantiate = -1;
  if (index.has_value()) {
    instantiate = -1000 - *index;
  }
  int added = -1;
  {
    UndoBlock undo("AI: Insert FX", UNDO_STATE_ALL);
    added = TrackFX_AddByName(track, add_name.c_str(), false, instantiate);
    if (added < 0 && instantiate != -1) {
      added = TrackFX_AddByName(track, add_name.c_str(), false, -1);
    }
    if (added >= 0) {
      refresh_reaper_ui();
    }
  }
  if (added < 0) {
    return std::nullopt;
  }
  return inspect_track_fx(track, added);
}

int copy_track_fx_chain(const std::string& source_track_id, const std::string& dest_track_id) {
  MediaTrack* src = find_track_by_id(source_track_id);
  MediaTrack* dest = find_track_by_id(dest_track_id);
  if (!src || !dest || src == dest || !TrackFX_CopyToTrack || !TrackFX_GetCount) {
    return -1;
  }
  const int count = TrackFX_GetCount(src);
  int copied = 0;
  for (int i = 0; i < count; ++i) {
    const int dest_pos = TrackFX_GetCount(dest);
    TrackFX_CopyToTrack(src, i, dest, dest_pos, false);
    ++copied;
  }
  refresh_reaper_ui();
  return copied;
}

bool remove_track_fx(const std::string& track_id, int fx_index) {
  MediaTrack* track = find_track_by_id(track_id);
  if (!track || fx_index < 0 || !TrackFX_Delete) {
    return false;
  }
  bool ok = false;
  {
    UndoBlock undo("AI: Remove FX", UNDO_STATE_ALL);
    ok = TrackFX_Delete(track, fx_index);
    if (ok) {
      refresh_reaper_ui();
    }
  }
  return ok;
}

bool set_track_fx_enabled(const std::string& track_id, int fx_index, bool enabled) {
  MediaTrack* track = find_track_by_id(track_id);
  if (!track || fx_index < 0 || !TrackFX_SetEnabled) {
    return false;
  }
  {
    UndoBlock undo(enabled ? "AI: Enable FX" : "AI: Disable FX", UNDO_STATE_ALL);
    TrackFX_SetEnabled(track, fx_index, enabled);
    refresh_reaper_ui();
  }
  return true;
}

std::optional<FxParamInfo> inspect_track_fx_param(MediaTrack* track, int fx_index, int param_index) {
  if (!track || fx_index < 0 || param_index < 0 || !TrackFX_GetNumParams || !TrackFX_GetParam) {
    return std::nullopt;
  }
  const int count = TrackFX_GetNumParams(track, fx_index);
  if (param_index >= count) {
    return std::nullopt;
  }
  FxParamInfo param;
  param.index = param_index;
  if (TrackFX_GetParamName) {
    char buf[256];
    buf[0] = '\0';
    if (TrackFX_GetParamName(track, fx_index, param_index, buf, static_cast<int>(sizeof(buf)))) {
      param.name = buf;
    }
  }
  if (TrackFX_GetParamIdent) {
    char buf[256];
    buf[0] = '\0';
    if (TrackFX_GetParamIdent(track, fx_index, param_index, buf, static_cast<int>(sizeof(buf)))) {
      param.ident = buf;
    }
  }
  param.value = TrackFX_GetParam(track, fx_index, param_index, &param.min, &param.max);
  if (TrackFX_GetFormattedParamValue) {
    char buf[256];
    buf[0] = '\0';
    if (TrackFX_GetFormattedParamValue(track, fx_index, param_index, buf, static_cast<int>(sizeof(buf)))) {
      param.formatted = buf;
    }
  }
  param.automatable = true;
  return param;
}

std::vector<FxParamInfo> list_track_fx_params(MediaTrack* track, int fx_index) {
  std::vector<FxParamInfo> params;
  if (!track || fx_index < 0 || !TrackFX_GetNumParams) {
    return params;
  }
  const int count = TrackFX_GetNumParams(track, fx_index);
  params.reserve(static_cast<std::size_t>((std::min)(count, kMaxFxParams)));
  for (int i = 0; i < count && i < kMaxFxParams; ++i) {
    if (auto param = inspect_track_fx_param(track, fx_index, i)) {
      params.push_back(*param);
    }
  }
  return params;
}

std::optional<FxParamInfo> find_track_fx_param(MediaTrack* track, int fx_index,
                                               const std::optional<int>& param_index,
                                               const std::string& param_name) {
  if (param_index.has_value()) {
    return inspect_track_fx_param(track, fx_index, *param_index);
  }
  const int found = find_param_index(track, fx_index, param_name);
  if (found < 0) {
    return std::nullopt;
  }
  return inspect_track_fx_param(track, fx_index, found);
}

std::optional<FxParamInfo> set_track_fx_param(MediaTrack* track, int fx_index, int param_index, double value) {
  auto current = inspect_track_fx_param(track, fx_index, param_index);
  if (!current || !TrackFX_SetParam) {
    return std::nullopt;
  }
  const double clamped = std::min(current->max, std::max(current->min, value));
  {
    UndoBlock undo("AI: Set FX parameter", UNDO_STATE_ALL);
    if (!TrackFX_SetParam(track, fx_index, param_index, clamped)) {
      return std::nullopt;
    }
    if (TrackFX_EndParamEdit) {
      TrackFX_EndParamEdit(track, fx_index, param_index);
    }
    refresh_reaper_ui();
  }
  return inspect_track_fx_param(track, fx_index, param_index);
}

}  // namespace rpos
