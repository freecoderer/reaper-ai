#pragma once

#include <nlohmann/json.hpp>
#include <string>

#include "protocol/messages.h"

namespace rpos {

DecodeResult parse_command_object(const std::string& request_id, const nlohmann::json& command_json);
DecodeResult parse_request_line(const std::string& line);
std::string serialize_response(const Response& response);

}  // namespace rpos
