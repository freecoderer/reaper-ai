#pragma once

#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace rpos {

nlohmann::json compact_project_context(const nlohmann::json& snapshot);
nlohmann::json selected_project_context(const nlohmann::json& snapshot);
nlohmann::json section_project_context(const nlohmann::json& snapshot, const std::string& section_id,
                                       const std::string& section_type, int occurrence);

std::optional<nlohmann::json> find_section_json(const nlohmann::json& snapshot, const std::string& section_id,
                                                const std::string& section_type, int occurrence);

}  // namespace rpos
