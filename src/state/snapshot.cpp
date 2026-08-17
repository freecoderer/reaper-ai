#include "state/snapshot.h"

#include "plugins/capabilities.h"
#include "reaper/fx.h"
#include "reaper/items.h"
#include "reaper/project.h"
#include "reaper/undo.h"
#include "state/analyze.h"
#include "state/context.h"
#include "state/inspector.h"
#include "transactions/history.h"
#include "utility/version.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <string>

namespace rpos {

nlohmann::json inspect_project_metadata() {
  nlohmann::json meta = {
      {"extension", kExtensionName},
      {"extensionVersion", kExtensionVersion},
  };
  if (GetAppVersion) {
    const char* version = GetAppVersion();
    if (version && *version) {
      meta["reaperVersion"] = version;
    }
  }
  return meta;
}

nlohmann::json inspect_undo_state() {
  const char* undo = current_undo_label();
  const char* redo = current_redo_label();
  return {
      {"canUndo", undo != nullptr},
      {"undoLabel", undo ? undo : ""},
      {"canRedo", redo != nullptr},
      {"redoLabel", redo ? redo : ""},
  };
}

nlohmann::json inspect_installed_plugins_snapshot(int limit) {
  nlohmann::json plugins = nlohmann::json::array();
  if (limit <= 0) {
    return plugins;
  }
  for (const PluginDescription& plugin : list_installed_plugins("", limit)) {
    nlohmann::json caps = nlohmann::json::array();
    for (const std::string& cap : plugin.capabilities) {
      caps.push_back(cap);
    }
    plugins.push_back({
        {"pluginId", plugin.plugin_id},
        {"name", plugin.name},
        {"shortName", plugin.short_name},
        {"ident", plugin.ident},
        {"vendor", plugin.vendor},
        {"type", plugin.type},
        {"capabilities", std::move(caps)},
    });
  }
  return plugins;
}

nlohmann::json build_project_snapshot(bool attach_analysis, int plugin_limit) {
  nlohmann::json snapshot = inspect_project_state();
  snapshot["kind"] = "ProjectSnapshot";
  snapshot["readOnly"] = true;
  snapshot["project"] = inspect_project_metadata();
  snapshot["plugins"] = inspect_installed_plugins_snapshot(plugin_limit);
  snapshot["history"] = history_json();
  snapshot["undo"] = inspect_undo_state();

  nlohmann::json mix_tracks = nlohmann::json::array();
  nlohmann::json layer_tracks = nlohmann::json::array();
  if (snapshot.contains("tracks") && snapshot["tracks"].is_array()) {
    for (const auto& track : snapshot["tracks"]) {
      if (!track.is_object()) {
        continue;
      }
      mix_tracks.push_back({
          {"id", track.value("id", "")},
          {"name", track.value("name", "")},
          {"volume", track.value("volume", 1.0)},
          {"pan", track.value("pan", 0.0)},
          {"mute", track.value("mute", false)},
          {"fxCount", track.contains("fx") && track["fx"].is_array() ? track["fx"].size() : 0},
      });
      const std::string name = track.value("name", "");
      if (name == "AI Layer" || name.rfind("AI Layer", 0) == 0) {
        layer_tracks.push_back({{"id", track.value("id", "")}, {"name", name}});
      }
    }
  }
  snapshot["mix"] = {{"tracks", std::move(mix_tracks)}};
  snapshot["arrangement"] = {{"layerTracks", std::move(layer_tracks)}};

  if (attach_analysis) {
    SourceResolveError error;
    if (auto item = resolve_analysis_source("", "", &error)) {
      SourceResolveError analyze_error;
      nlohmann::json analysis = analyze_item_json(*item, &analyze_error);
      if (analysis.is_object() && analysis.contains("sourceKind")) {
        snapshot["analysis"] = std::move(analysis);
      }
    }
  }
  snapshot["context"] = compact_project_context(snapshot);
  return snapshot;
}

}  // namespace rpos
