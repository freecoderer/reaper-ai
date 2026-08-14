#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace rpos {

bool parse_result_ref(const std::string& value, int* index, std::string* field);
std::string dummy_id_for_ref_field(const std::string& field);
bool apply_result_refs(nlohmann::json& value, const std::vector<nlohmann::json>& results, std::string* error);
bool subst_refs_for_validation(nlohmann::json& value, int command_index, std::string* error);

}  // namespace rpos
