#include "state/context.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace rpos {
namespace {

double json_number(const nlohmann::json& value, double fallback = 0.0) {
  if (value.is_number()) {
    return value.get<double>();
  }
  return fallback;
}

nlohmann::json compact_item(const nlohmann::json& item) {
  const auto notes = item.contains("notes") && item["notes"].is_array() ? item["notes"] : nlohmann::json::array();
  return {
      {"id", item.value("id", "")},
      {"name", item.value("name", "")},
      {"type", item.value("type", "")},
      {"startSeconds", item.value("startSeconds", 0.0)},
      {"lengthSeconds", item.value("lengthSeconds", 0.0)},
      {"noteCount", notes.size()},
  };
}

nlohmann::json compact_fx(const nlohmann::json& fx) {
  return {
      {"id", fx.value("id", "")},
      {"index", fx.value("index", 0)},
      {"name", fx.value("name", "")},
      {"type", fx.value("type", "")},
      {"enabled", fx.value("enabled", true)},
  };
}

nlohmann::json compact_send(const nlohmann::json& send) {
  return {
      {"index", send.value("index", 0)},
      {"destTrackId", send.value("destTrackId", "")},
      {"destName", send.value("destName", "")},
      {"volume", send.value("volume", 1.0)},
      {"mute", send.value("mute", false)},
  };
}

nlohmann::json compact_track(const nlohmann::json& track) {
  nlohmann::json items = nlohmann::json::array();
  nlohmann::json fx = nlohmann::json::array();
  nlohmann::json sends = nlohmann::json::array();
  int envelope_count = 0;
  if (track.contains("items") && track["items"].is_array()) {
    for (const auto& item : track["items"]) {
      if (item.is_object()) {
        items.push_back(compact_item(item));
      }
    }
  }
  if (track.contains("fx") && track["fx"].is_array()) {
    for (const auto& slot : track["fx"]) {
      if (slot.is_object()) {
        fx.push_back(compact_fx(slot));
      }
    }
  }
  if (track.contains("sends") && track["sends"].is_array()) {
    for (const auto& send : track["sends"]) {
      if (send.is_object()) {
        sends.push_back(compact_send(send));
      }
    }
  }
  if (track.contains("automation") && track["automation"].is_array()) {
    envelope_count = static_cast<int>(track["automation"].size());
  }
  return {
      {"id", track.value("id", "")},
      {"name", track.value("name", "")},
      {"index", track.value("index", 0)},
      {"volume", track.value("volume", 1.0)},
      {"pan", track.value("pan", 0.0)},
      {"mute", track.value("mute", false)},
      {"solo", track.value("solo", false)},
      {"itemCount", items.size()},
      {"items", std::move(items)},
      {"fx", std::move(fx)},
      {"sends", std::move(sends)},
      {"automationEnvelopeCount", envelope_count},
  };
}

nlohmann::json compact_analysis(const nlohmann::json& analysis) {
  if (!analysis.is_object()) {
    return nlohmann::json::object();
  }
  nlohmann::json out = {
      {"sourceKind", analysis.value("sourceKind", "")},
      {"itemId", analysis.value("itemId", "")},
      {"trackId", analysis.value("trackId", "")},
      {"bpm", analysis.value("bpm", nlohmann::json())},
      {"bpmConfidence", analysis.value("bpmConfidence", nlohmann::json())},
      {"lengthSeconds", analysis.value("lengthSeconds", nlohmann::json())},
  };
  if (analysis.contains("groove") && analysis["groove"].is_object()) {
    out["groove"] = analysis["groove"];
  }
  if (analysis.contains("harmony") && analysis["harmony"].is_object()) {
    nlohmann::json harmony = analysis["harmony"];
    if (harmony.contains("chords") && harmony["chords"].is_array() && harmony["chords"].size() > 24) {
      harmony["chords"] = nlohmann::json(harmony["chords"].begin(), harmony["chords"].begin() + 24);
      harmony["chordCount"] = analysis["harmony"]["chords"].size();
    }
    out["harmony"] = std::move(harmony);
  }
  return out;
}

nlohmann::json compact_plugins(const nlohmann::json& plugins) {
  nlohmann::json out = nlohmann::json::array();
  if (!plugins.is_array()) {
    return out;
  }
  const std::size_t cap = (std::min)(plugins.size(), static_cast<std::size_t>(48));
  for (std::size_t i = 0; i < cap; ++i) {
    const auto& plugin = plugins[i];
    if (!plugin.is_object()) {
      continue;
    }
    out.push_back({
        {"pluginId", plugin.value("pluginId", "")},
        {"name", plugin.value("name", "")},
        {"type", plugin.value("type", "")},
        {"capabilities", plugin.value("capabilities", nlohmann::json::array())},
    });
  }
  return out;
}

bool item_overlaps(const nlohmann::json& item, double start, double end) {
  const double item_start = json_number(item.value("startSeconds", 0.0));
  const double item_end = item_start + json_number(item.value("lengthSeconds", 0.0));
  return item_start < end - 1e-4 && item_end > start + 1e-4;
}

}  // namespace

std::optional<nlohmann::json> find_section_json(const nlohmann::json& snapshot, const std::string& section_id,
                                                const std::string& section_type, int occurrence) {
  if (!snapshot.contains("sections") || !snapshot["sections"].is_array()) {
    return std::nullopt;
  }
  std::vector<nlohmann::json> matched;
  for (const auto& section : snapshot["sections"]) {
    if (!section.is_object()) {
      continue;
    }
    if (!section_id.empty()) {
      if (section.value("id", "") == section_id) {
        return section;
      }
      continue;
    }
    if (!section_type.empty() && section.value("type", "") == section_type) {
      matched.push_back(section);
    }
  }
  if (!section_id.empty()) {
    return std::nullopt;
  }
  std::sort(matched.begin(), matched.end(), [](const nlohmann::json& a, const nlohmann::json& b) {
    return json_number(a.value("startSeconds", 0.0)) < json_number(b.value("startSeconds", 0.0));
  });
  if (matched.empty()) {
    return std::nullopt;
  }
  if (occurrence < 0) {
    return matched.back();
  }
  if (occurrence < 1 || occurrence > static_cast<int>(matched.size())) {
    return std::nullopt;
  }
  return matched[static_cast<std::size_t>(occurrence - 1)];
}

nlohmann::json compact_project_context(const nlohmann::json& snapshot) {
  nlohmann::json tracks = nlohmann::json::array();
  nlohmann::json mix_tracks = nlohmann::json::array();
  nlohmann::json layer_tracks = nlohmann::json::array();
  if (snapshot.contains("tracks") && snapshot["tracks"].is_array()) {
    for (const auto& track : snapshot["tracks"]) {
      if (!track.is_object()) {
        continue;
      }
      nlohmann::json compact = compact_track(track);
      const std::string name = compact.value("name", "");
      if (name == "AI Layer" || name.rfind("AI Layer", 0) == 0) {
        layer_tracks.push_back({{"id", compact.value("id", "")}, {"name", name}});
      }
      mix_tracks.push_back({
          {"id", compact.value("id", "")},
          {"name", name},
          {"volume", compact.value("volume", 1.0)},
          {"pan", compact.value("pan", 0.0)},
          {"mute", compact.value("mute", false)},
      });
      tracks.push_back(std::move(compact));
    }
  }

  nlohmann::json history = nlohmann::json::array();
  if (snapshot.contains("history") && snapshot["history"].is_object() &&
      snapshot["history"].contains("transactions") && snapshot["history"]["transactions"].is_array()) {
    const auto& txns = snapshot["history"]["transactions"];
    const std::size_t start = txns.size() > 8 ? txns.size() - 8 : 0;
    for (std::size_t i = start; i < txns.size(); ++i) {
      history.push_back(txns[i]);
    }
  }

  nlohmann::json context = {
      {"kind", "ProjectContext"},
      {"readOnly", true},
      {"tempo", snapshot.value("tempo", nlohmann::json())},
      {"timeSignature", snapshot.value("timeSignature", nlohmann::json())},
      {"lengthSeconds", snapshot.value("lengthSeconds", nlohmann::json())},
      {"transport", snapshot.value("transport", nlohmann::json::object())},
      {"project", snapshot.value("project", nlohmann::json::object())},
      {"selection", snapshot.value("selection", nlohmann::json::object())},
      {"trackCount", tracks.size()},
      {"tracks", std::move(tracks)},
      {"sections", snapshot.value("sections", nlohmann::json::array())},
      {"mix", {{"tracks", std::move(mix_tracks)}}},
      {"arrangement", {{"layerTracks", std::move(layer_tracks)}}},
      {"plugins", compact_plugins(snapshot.value("plugins", nlohmann::json::array()))},
      {"history", std::move(history)},
      {"undo", snapshot.value("undo", nlohmann::json::object())},
  };
  if (snapshot.contains("analysis")) {
    context["analysis"] = compact_analysis(snapshot["analysis"]);
  }
  return context;
}

nlohmann::json selected_project_context(const nlohmann::json& snapshot) {
  nlohmann::json compact = compact_project_context(snapshot);
  const auto selection = snapshot.value("selection", nlohmann::json::object());
  std::vector<std::string> track_ids;
  std::vector<std::string> item_ids;
  if (selection.contains("trackIds") && selection["trackIds"].is_array()) {
    for (const auto& id : selection["trackIds"]) {
      if (id.is_string()) {
        track_ids.push_back(id.get<std::string>());
      }
    }
  }
  if (selection.contains("itemIds") && selection["itemIds"].is_array()) {
    for (const auto& id : selection["itemIds"]) {
      if (id.is_string()) {
        item_ids.push_back(id.get<std::string>());
      }
    }
  }
  if (track_ids.empty() && item_ids.empty()) {
    compact["kind"] = "SelectedContext";
    compact["emptySelection"] = true;
    return compact;
  }

  nlohmann::json filtered = nlohmann::json::array();
  for (const auto& track : compact["tracks"]) {
    const std::string id = track.value("id", "");
    bool keep = std::find(track_ids.begin(), track_ids.end(), id) != track_ids.end();
    nlohmann::json items = nlohmann::json::array();
    if (track.contains("items") && track["items"].is_array()) {
      for (const auto& item : track["items"]) {
        const std::string item_id = item.value("id", "");
        if (std::find(item_ids.begin(), item_ids.end(), item_id) != item_ids.end()) {
          items.push_back(item);
          keep = true;
        }
      }
    }
    if (!keep) {
      continue;
    }
    nlohmann::json row = track;
    if (!items.empty()) {
      row["items"] = std::move(items);
      row["itemCount"] = row["items"].size();
    }
    filtered.push_back(std::move(row));
  }
  compact["kind"] = "SelectedContext";
  compact["emptySelection"] = false;
  compact["tracks"] = std::move(filtered);
  compact["trackCount"] = compact["tracks"].size();
  return compact;
}

nlohmann::json section_project_context(const nlohmann::json& snapshot, const std::string& section_id,
                                       const std::string& section_type, int occurrence) {
  auto section = find_section_json(snapshot, section_id, section_type, occurrence);
  nlohmann::json compact = compact_project_context(snapshot);
  compact["kind"] = "SectionContext";
  if (!section) {
    compact["section"] = nullptr;
    compact["tracks"] = nlohmann::json::array();
    compact["trackCount"] = 0;
    return compact;
  }
  const double start = json_number(section->value("startSeconds", 0.0));
  const double end = json_number(section->value("endSeconds", 0.0));
  nlohmann::json filtered = nlohmann::json::array();
  for (const auto& track : compact["tracks"]) {
    nlohmann::json items = nlohmann::json::array();
    if (track.contains("items") && track["items"].is_array()) {
      for (const auto& item : track["items"]) {
        if (item_overlaps(item, start, end)) {
          items.push_back(item);
        }
      }
    }
    if (items.empty()) {
      continue;
    }
    nlohmann::json row = track;
    row["items"] = std::move(items);
    row["itemCount"] = row["items"].size();
    filtered.push_back(std::move(row));
  }
  compact["section"] = *section;
  compact["tracks"] = std::move(filtered);
  compact["trackCount"] = compact["tracks"].size();
  return compact;
}

}  // namespace rpos
