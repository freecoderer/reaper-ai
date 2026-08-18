#include "reaper/sections.h"

#include "commands/section_type.h"
#include "reaper/markers.h"
#include "reaper/undo.h"
#include "timeline/reaper_map.h"
#include "utility/uuid.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#ifndef UNDO_STATE_ALL
#define UNDO_STATE_ALL -1
#endif

#include <cmath>
#include <cstring>
#include <nlohmann/json.hpp>

namespace rpos {
namespace {

constexpr const char* kExtName = "reaper_production_os";
constexpr const char* kSectionsKey = "sections";
constexpr double kRegionMatchEpsilon = 0.001;
constexpr std::size_t kExtStateBytes = 65536;

nlohmann::json musical_json(const MusicalPosition& pos) {
  return {{"bar", pos.bar}, {"beat", pos.beat}, {"tick", pos.tick}};
}

double pretty_bars(double bars) {
  if (!std::isfinite(bars) || bars < 0.0) {
    return 0.0;
  }
  const double rounded = std::round(bars);
  if (std::abs(bars - rounded) < 0.02) {
    return rounded;
  }
  return bars;
}

void fill_musical(SectionInfo& info) {
  info.start = project_seconds_to_musical(info.start_seconds);
  info.end = project_seconds_to_musical(info.end_seconds);
  info.start_bar = info.start.bar;
  const double start_qn = project_seconds_to_qn(info.start_seconds);
  const double end_qn = project_seconds_to_qn(info.end_seconds);
  const TimeSignature ts = project_time_signature_at(info.start_seconds);
  const double bar_qn = qn_per_bar(ts);
  info.length_bars = bar_qn > 0.0 ? pretty_bars((end_qn - start_qn) / bar_qn) : 0.0;
}

nlohmann::json load_section_store() {
  if (!GetProjExtState) {
    return nlohmann::json::array();
  }
  std::string buffer(kExtStateBytes, '\0');
  const int found = GetProjExtState(
      nullptr, kExtName, kSectionsKey, buffer.data(), static_cast<int>(buffer.size()));
  if (found <= 0) {
    return nlohmann::json::array();
  }
  const std::size_t len = std::strlen(buffer.c_str());
  if (len == 0) {
    return nlohmann::json::array();
  }
  nlohmann::json parsed = nlohmann::json::parse(buffer.c_str(), buffer.c_str() + len, nullptr, false);
  if (!parsed.is_array()) {
    return nlohmann::json::array();
  }
  return parsed;
}

bool save_section_store(const nlohmann::json& store) {
  if (!SetProjExtState) {
    return false;
  }
  const std::string dumped = store.dump();
  return SetProjExtState(nullptr, kExtName, kSectionsKey, dumped.c_str()) != 0;
}

bool times_match(double a, double b) {
  return std::abs(a - b) <= kRegionMatchEpsilon;
}

std::optional<RegionInfo> match_region(const nlohmann::json& record) {
  const std::string name = record.value("name", "");
  const double start = record.value("startSeconds", -1.0);
  const double end = record.value("endSeconds", -1.0);
  std::optional<RegionInfo> unique_time;
  int time_matches = 0;
  std::optional<RegionInfo> unique_name;
  int name_matches = 0;
  for (const RegionInfo& region : list_regions()) {
    const bool time_ok = times_match(region.start_seconds, start) && times_match(region.end_seconds, end);
    if (time_ok && region.name == name) {
      return region;
    }
    if (time_ok) {
      unique_time = region;
      ++time_matches;
    }
    if (region.name == name) {
      unique_name = region;
      ++name_matches;
    }
  }
  if (time_matches == 1) {
    return unique_time;
  }
  if (name_matches == 1) {
    return unique_name;
  }
  return std::nullopt;
}

nlohmann::json live_section_store(const nlohmann::json& store) {
  nlohmann::json kept = nlohmann::json::array();
  std::vector<std::string> used_regions;
  for (const nlohmann::json& record : store) {
    if (!record.is_object() || !record.contains("id") || !record["id"].is_string()) {
      continue;
    }
    auto region = match_region(record);
    if (!region) {
      continue;
    }
    bool duplicate = false;
    for (const std::string& used : used_regions) {
      if (used == region->id) {
        duplicate = true;
        break;
      }
    }
    if (duplicate) {
      continue;
    }
    used_regions.push_back(region->id);
    kept.push_back(record);
  }
  return kept;
}

SectionInfo from_region(
    const std::string& section_id, const std::string& type, const RegionInfo& region) {
  SectionInfo info;
  info.id = section_id;
  info.region_id = region.id;
  info.name = region.name;
  info.type = type.empty() ? infer_section_type(region.name) : type;
  info.start_seconds = region.start_seconds;
  info.end_seconds = region.end_seconds;
  fill_musical(info);
  return info;
}

nlohmann::json section_fields(const SectionInfo& section) {
  return {
      {"regionId", section.region_id},
      {"name", section.name},
      {"type", section.type},
      {"startSeconds", section.start_seconds},
      {"endSeconds", section.end_seconds},
      {"startBar", section.start_bar},
      {"lengthBars", section.length_bars},
      {"start", musical_json(section.start)},
      {"end", musical_json(section.end)},
  };
}

}  // namespace

nlohmann::json section_result_json(const SectionInfo& section) {
  nlohmann::json json = section_fields(section);
  json["sectionId"] = section.id;
  return json;
}

nlohmann::json section_inspector_json(const SectionInfo& section) {
  nlohmann::json json = section_fields(section);
  json["id"] = section.id;
  return json;
}

std::vector<SectionInfo> list_sections() {
  std::vector<SectionInfo> sections;
  for (const nlohmann::json& record : live_section_store(load_section_store())) {
    auto region = match_region(record);
    if (!region) {
      continue;
    }
    sections.push_back(from_region(
        record["id"].get<std::string>(), record.value("type", ""), *region));
  }
  return sections;
}

std::optional<SectionInfo> find_section(const std::string& section_id) {
  for (const SectionInfo& section : list_sections()) {
    if (section.id == section_id) {
      return section;
    }
  }
  return std::nullopt;
}

std::optional<SectionInfo> create_section(
    const std::string& name, const std::string& section_type, double start_seconds, double end_seconds) {
  UndoBlock undo("AI: Create section", UNDO_STATE_ALL);
  auto region = create_region(name, start_seconds, end_seconds);
  if (!region) {
    return std::nullopt;
  }

  std::string type = section_type;
  if (type.empty()) {
    type = infer_section_type(name);
  } else if (auto normalized = normalize_section_type(type)) {
    type = *normalized;
  }

  const std::string section_id = std::string("section_") + make_uuid();
  nlohmann::json store = live_section_store(load_section_store());
  store.push_back({
      {"id", section_id},
      {"name", name},
      {"type", type},
      {"startSeconds", region->start_seconds},
      {"endSeconds", region->end_seconds},
  });
  if (!save_section_store(store)) {
    delete_region(region->id);
    return std::nullopt;
  }
  return from_region(section_id, type, *region);
}

std::optional<SectionInfo> update_section(
    const std::string& section_id,
    const std::string& name,
    const std::string& section_type,
    std::optional<double> start_seconds,
    std::optional<double> end_seconds) {
  auto existing = find_section(section_id);
  if (!existing) {
    return std::nullopt;
  }

  const std::string new_name = name.empty() ? existing->name : name;
  std::string new_type = existing->type;
  if (!section_type.empty()) {
    if (auto normalized = normalize_section_type(section_type)) {
      new_type = *normalized;
    } else {
      new_type = section_type;
    }
  }
  const double new_start = start_seconds.value_or(existing->start_seconds);
  const double new_end = end_seconds.value_or(existing->end_seconds);
  if (new_end <= new_start) {
    return std::nullopt;
  }

  UndoBlock undo("AI: Update section", UNDO_STATE_ALL);
  if (!update_region(existing->region_id, new_name, new_start, new_end)) {
    return std::nullopt;
  }

  nlohmann::json store = load_section_store();
  bool found = false;
  for (nlohmann::json& record : store) {
    if (!record.is_object() || record.value("id", "") != section_id) {
      continue;
    }
    record["name"] = new_name;
    record["type"] = new_type;
    record["startSeconds"] = new_start;
    record["endSeconds"] = new_end;
    found = true;
  }
  if (!found || !save_section_store(live_section_store(store))) {
    return std::nullopt;
  }
  return find_section(section_id);
}

bool delete_section(const std::string& section_id) {
  nlohmann::json store = load_section_store();
  nlohmann::json kept = nlohmann::json::array();
  nlohmann::json found = nlohmann::json::object();
  bool present = false;
  for (const nlohmann::json& record : store) {
    if (record.is_object() && record.value("id", "") == section_id) {
      found = record;
      present = true;
      continue;
    }
    kept.push_back(record);
  }
  if (!present) {
    return false;
  }

  UndoBlock undo("AI: Delete section", UNDO_STATE_ALL);
  if (auto region = match_region(found)) {
    delete_region(region->id);
  }
  return save_section_store(live_section_store(kept));
}

}  // namespace rpos
