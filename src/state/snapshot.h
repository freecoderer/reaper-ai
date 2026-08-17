#pragma once

#include <nlohmann/json.hpp>

namespace rpos {

nlohmann::json inspect_project_metadata();
nlohmann::json inspect_undo_state();
nlohmann::json inspect_installed_plugins_snapshot(int limit);
nlohmann::json build_project_snapshot(bool attach_analysis, int plugin_limit);

}  // namespace rpos
