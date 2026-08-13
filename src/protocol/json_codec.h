#pragma once

#include <string>

#include "protocol/messages.h"

namespace rpos {

DecodeResult parse_request_line(const std::string& line);
std::string serialize_response(const Response& response);

}  // namespace rpos
