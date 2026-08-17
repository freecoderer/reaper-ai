#pragma once

#include <string>
#include <vector>

namespace rpos {

struct PluginDescription {
  std::string plugin_id;
  std::string name;
  std::string short_name;
  std::string ident;
  std::string vendor;
  std::string type;
  std::vector<std::string> capabilities;
};

std::string make_plugin_id(const std::string& ident_or_name);
std::string plugin_type_from_label(const std::string& name, const std::string& ident);
std::string plugin_vendor_from_name(const std::string& name);
std::string plugin_short_name(const std::string& name);
std::vector<std::string> plugin_capabilities_for(const std::string& name, const std::string& ident);
PluginDescription describe_plugin(const std::string& name, const std::string& ident);
bool plugin_matches_query(const PluginDescription& plugin, const std::string& query);
bool plugin_has_capability(const PluginDescription& plugin, const std::string& capability);

}  // namespace rpos
