#pragma once

#include <filesystem>
#include <string>

namespace rpos {

bool download_https_file(const std::string& url, const std::filesystem::path& dest, std::size_t max_bytes,
                         std::string* error);

}  // namespace rpos
