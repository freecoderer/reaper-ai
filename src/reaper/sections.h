#pragma once

#include "timeline/convert.h"

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

namespace rpos {

struct SectionInfo {
  std::string id;
  std::string region_id;
  std::string name;
  std::string type;
  double start_seconds = 0.0;
  double end_seconds = 0.0;
  MusicalPosition start;
  MusicalPosition end;
  int start_bar = 1;
  double length_bars = 0.0;
};

nlohmann::json section_result_json(const SectionInfo& section);
nlohmann::json section_inspector_json(const SectionInfo& section);

std::vector<SectionInfo> list_sections();
std::optional<SectionInfo> find_section(const std::string& section_id);
std::optional<SectionInfo> create_section(
    const std::string& name, const std::string& section_type, double start_seconds, double end_seconds);
std::optional<SectionInfo> update_section(
    const std::string& section_id,
    const std::string& name,
    const std::string& section_type,
    std::optional<double> start_seconds,
    std::optional<double> end_seconds);
bool delete_section(const std::string& section_id);

}  // namespace rpos
