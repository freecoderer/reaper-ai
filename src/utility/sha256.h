#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace rpos {

std::string sha256_hex(const void* data, std::size_t size);
bool sha256_hex_equal(const std::string& a, const std::string& b);

}  // namespace rpos
