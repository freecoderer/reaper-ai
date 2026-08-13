#pragma once

#include <string>

namespace rpos {

void log_init(const char* resource_path);
void log_info(const std::string& message);
void log_shutdown();

}  // namespace rpos
