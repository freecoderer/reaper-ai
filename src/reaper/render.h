#pragma once

#include <optional>
#include <string>

namespace rpos {

// Native master-mix render of [start, end) into an allowlisted WAV under
// <resource>/reaper-ai/renders/. Restores the user's render settings.
// Does not mutate the RPP. Fails closed if the file is missing.
std::optional<std::string> render_master_range(double start_seconds, double end_seconds, std::string* error);

}  // namespace rpos
