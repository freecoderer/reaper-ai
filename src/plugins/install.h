#pragma once

#include <nlohmann/json.hpp>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace rpos {

inline constexpr const char* kPluginAllowlistFileName = "plugin-allowlist.json";
inline constexpr const char* kPluginOsRelDir = "reaper-ai";
inline constexpr const char* kPluginInboxRelDir = "plugin-inbox";
inline constexpr std::size_t kMaxPluginDownloadBytes = 64ull * 1024ull * 1024ull;

struct PluginAllowlistEntry {
  std::string id;
  std::string file_name;
  std::string kind;
  std::string sha256;
  std::string url;
  std::string source;
};

struct PluginAllowlist {
  std::vector<PluginAllowlistEntry> entries;
};

std::filesystem::path plugin_os_dir(const std::filesystem::path& resource);
std::filesystem::path plugin_allowlist_path(const std::filesystem::path& resource);
std::filesystem::path plugin_inbox_dir(const std::filesystem::path& resource);
std::filesystem::path plugin_dest_dir(const std::filesystem::path& resource, const std::string& kind);

bool looks_like_url(const std::string& value);
bool is_installer_extension(const std::string& file_name);
bool sanitize_plugin_file_name(const std::string& name, std::string* out, std::string* error);
bool is_pinned_https_url(const std::string& url, std::string* error);
std::string kind_from_file_name(const std::string& file_name);

bool parse_plugin_allowlist(const nlohmann::json& json, PluginAllowlist* out, std::string* error);
bool load_plugin_allowlist(const std::filesystem::path& path, PluginAllowlist* out, std::string* error);

const PluginAllowlistEntry* find_allowlist_entry(const PluginAllowlist& list, const std::string& id,
                                                 const std::string& file_name);

std::string sha256_hex_file(const std::filesystem::path& path, std::string* error);
bool copy_plugin_file(const std::filesystem::path& src, const std::filesystem::path& dest, std::string* error);
bool ensure_vst_search_path(const std::filesystem::path& resource, const std::filesystem::path& vst_dir,
                            bool* changed, std::string* error);

nlohmann::json allowlist_entry_status_json(const PluginAllowlistEntry& entry, bool inbox_present, bool installed,
                                           bool visible);

}  // namespace rpos
