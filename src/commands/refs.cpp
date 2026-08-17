#include "commands/refs.h"

#include <cctype>
#include <cstdlib>

namespace rpos {
namespace {

template <typename Fn>
bool walk_json(nlohmann::json& value, Fn&& fn, std::string* error) {
  if (value.is_object()) {
    for (auto it = value.begin(); it != value.end(); ++it) {
      if (!walk_json(it.value(), fn, error)) {
        return false;
      }
    }
    return true;
  }
  if (value.is_array()) {
    for (auto& element : value) {
      if (!walk_json(element, fn, error)) {
        return false;
      }
    }
    return true;
  }
  if (value.is_string()) {
    return fn(value, error);
  }
  return true;
}

}  // namespace

bool parse_result_ref(const std::string& value, int* index, std::string* field) {
  if (value.size() < 4 || value[0] != '$') {
    return false;
  }
  std::size_t i = 1;
  if (i >= value.size() || value[i] < '0' || value[i] > '9') {
    return false;
  }
  while (i < value.size() && value[i] >= '0' && value[i] <= '9') {
    ++i;
  }
  if (i >= value.size() || value[i] != '.') {
    return false;
  }
  const std::string index_text = value.substr(1, i - 1);
  ++i;
  if (i >= value.size() || !std::isalpha(static_cast<unsigned char>(value[i]))) {
    return false;
  }
  const std::size_t field_start = i;
  ++i;
  while (i < value.size() && std::isalnum(static_cast<unsigned char>(value[i]))) {
    ++i;
  }
  if (i != value.size()) {
    return false;
  }
  char* end = nullptr;
  const long parsed = std::strtol(index_text.c_str(), &end, 10);
  if (!end || *end != '\0' || parsed < 0 || parsed > 100000) {
    return false;
  }
  if (index) {
    *index = static_cast<int>(parsed);
  }
  if (field) {
    *field = value.substr(field_start);
  }
  return true;
}

std::string dummy_id_for_ref_field(const std::string& field) {
  if (field == "itemId") {
    return "item_placeholder";
  }
  if (field == "noteId") {
    return "note_0_0_0";
  }
  if (field == "markerId") {
    return "marker_1";
  }
  if (field == "regionId") {
    return "region_1";
  }
  if (field == "sectionId") {
    return "section_placeholder";
  }
  if (field == "fxId") {
    return "fx_placeholder";
  }
  if (field == "pluginId") {
    return "plugin_0000000000000001";
  }
  if (field == "envelopeId") {
    return "env_placeholder_p0";
  }
  return "track_placeholder";
}

bool apply_result_refs(nlohmann::json& value, const std::vector<nlohmann::json>& results, std::string* error) {
  return walk_json(
      value,
      [&](nlohmann::json& node, std::string* err) {
        int index = -1;
        std::string field;
        if (!parse_result_ref(node.get<std::string>(), &index, &field)) {
          return true;
        }
        if (index < 0 || static_cast<std::size_t>(index) >= results.size()) {
          if (err) {
            *err = "result ref $" + std::to_string(index) + " is not available yet.";
          }
          return false;
        }
        const nlohmann::json& source = results[static_cast<std::size_t>(index)];
        if (!source.is_object() || !source.contains(field)) {
          if (err) {
            *err = "result $" + std::to_string(index) + " has no field '" + field + "'.";
          }
          return false;
        }
        const nlohmann::json& resolved = source[field];
        if (!resolved.is_string() && !resolved.is_number() && !resolved.is_boolean()) {
          if (err) {
            *err = "result ref $" + std::to_string(index) + "." + field + " must be a scalar.";
          }
          return false;
        }
        node = resolved;
        return true;
      },
      error);
}

bool subst_refs_for_validation(nlohmann::json& value, int command_index, std::string* error) {
  return walk_json(
      value,
      [&](nlohmann::json& node, std::string* err) {
        int index = -1;
        std::string field;
        if (!parse_result_ref(node.get<std::string>(), &index, &field)) {
          return true;
        }
        if (index < 0 || index >= command_index) {
          if (err) {
            *err = "result ref $" + std::to_string(index) +
                   " must refer to an earlier command in the transaction.";
          }
          return false;
        }
        node = dummy_id_for_ref_field(field);
        return true;
      },
      error);
}

}  // namespace rpos
