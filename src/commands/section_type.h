#pragma once

#include <optional>
#include <string>

namespace rpos {

std::optional<std::string> normalize_section_type(const std::string& raw);
std::string infer_section_type(const std::string& name);

}  // namespace rpos
