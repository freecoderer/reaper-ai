#include "plugins/install.h"

#include "utility/sha256.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>

namespace rpos {
namespace {

std::string ascii_lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

std::string trim_copy(const std::string& value) {
  std::size_t start = 0;
  while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
    ++start;
  }
  std::size_t end = value.size();
  while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
    --end;
  }
  return value.substr(start, end - start);
}

std::string json_string(const nlohmann::json& object, const char* key) {
  if (!object.contains(key) || !object[key].is_string()) {
    return {};
  }
  return object[key].get<std::string>();
}

bool valid_id(const std::string& id) {
  if (id.empty() || id.size() > 64) {
    return false;
  }
  for (unsigned char c : id) {
    if (!(std::isalnum(c) || c == '_' || c == '-')) {
      return false;
    }
  }
  return true;
}

}  // namespace

std::filesystem::path plugin_os_dir(const std::filesystem::path& resource) {
  return resource / kPluginOsRelDir;
}

std::filesystem::path plugin_allowlist_path(const std::filesystem::path& resource) {
  return plugin_os_dir(resource) / kPluginAllowlistFileName;
}

std::filesystem::path plugin_inbox_dir(const std::filesystem::path& resource) {
  return plugin_os_dir(resource) / kPluginInboxRelDir;
}

std::filesystem::path plugin_dest_dir(const std::filesystem::path& resource, const std::string& kind) {
  const std::string lowered = ascii_lower(kind);
  if (lowered == "jsfx") {
    return resource / "Effects" / "reaper_production_os" / "installed";
  }
  return plugin_os_dir(resource) / "installed-vst";
}

bool looks_like_url(const std::string& value) {
  const std::string lowered = ascii_lower(trim_copy(value));
  return lowered.rfind("http://", 0) == 0 || lowered.rfind("https://", 0) == 0 ||
         lowered.rfind("ftp://", 0) == 0 || lowered.rfind("www.", 0) == 0;
}

bool is_installer_extension(const std::string& file_name) {
  const auto dot = file_name.find_last_of('.');
  if (dot == std::string::npos || dot + 1 >= file_name.size()) {
    return true;
  }
  const std::string ext = ascii_lower(file_name.substr(dot + 1));
  return ext == "exe" || ext == "msi" || ext == "bat" || ext == "cmd" || ext == "ps1" || ext == "com" ||
         ext == "scr" || ext == "msu" || ext == "js" || ext == "vbs" || ext == "lnk" || ext == "zip" ||
         ext == "rar" || ext == "7z";
}

bool sanitize_plugin_file_name(const std::string& name, std::string* out, std::string* error) {
  const std::string trimmed = trim_copy(name);
  if (trimmed.empty() || trimmed.size() > 180) {
    if (error) {
      *error = "fileName must be 1-180 characters.";
    }
    return false;
  }
  if (trimmed.find("..") != std::string::npos || trimmed.find('/') != std::string::npos ||
      trimmed.find('\\') != std::string::npos || trimmed.find(':') != std::string::npos) {
    if (error) {
      *error = "fileName must be a basename without path separators.";
    }
    return false;
  }
  for (unsigned char c : trimmed) {
    if (!(std::isalnum(c) || c == '.' || c == '_' || c == '-')) {
      if (error) {
        *error = "fileName may contain only letters, digits, '.', '_', '-'.";
      }
      return false;
    }
  }
  if (is_installer_extension(trimmed)) {
    if (error) {
      *error = "CAPABILITY_GAP: installer/archive extensions are not installed by this OS.";
    }
    return false;
  }
  const std::string kind = kind_from_file_name(trimmed);
  if (kind.empty()) {
    if (error) {
      *error = "fileName must end in .jsfx, .vst3, or .dll.";
    }
    return false;
  }
  if (out) {
    *out = trimmed;
  }
  return true;
}

bool is_pinned_https_url(const std::string& url, std::string* error) {
  const std::string trimmed = trim_copy(url);
  if (trimmed.size() < 12 || trimmed.size() > 1024) {
    if (error) {
      *error = "url must be an https URL of 12-1024 characters.";
    }
    return false;
  }
  if (ascii_lower(trimmed).rfind("https://", 0) != 0) {
    if (error) {
      *error = "url must be https:// (http and other schemes are rejected).";
    }
    return false;
  }
  const std::string rest = trimmed.substr(8);
  if (rest.find('@') != std::string::npos) {
    if (error) {
      *error = "url must not include userinfo.";
    }
    return false;
  }
  if (rest.empty() || rest[0] == '/' || rest.find(' ') != std::string::npos) {
    if (error) {
      *error = "url host is missing or invalid.";
    }
    return false;
  }
  return true;
}

std::string kind_from_file_name(const std::string& file_name) {
  const auto dot = file_name.find_last_of('.');
  if (dot == std::string::npos) {
    return {};
  }
  const std::string ext = ascii_lower(file_name.substr(dot + 1));
  if (ext == "jsfx") {
    return "jsfx";
  }
  if (ext == "vst3") {
    return "vst3";
  }
  if (ext == "dll") {
    return "vst2";
  }
  return {};
}

bool parse_plugin_allowlist(const nlohmann::json& json, PluginAllowlist* out, std::string* error) {
  if (!out) {
    return false;
  }
  out->entries.clear();
  if (!json.is_object()) {
    if (error) {
      *error = "allowlist must be a JSON object.";
    }
    return false;
  }
  const nlohmann::json* plugins = nullptr;
  if (json.contains("plugins") && json["plugins"].is_array()) {
    plugins = &json["plugins"];
  } else if (json.contains("entries") && json["entries"].is_array()) {
    plugins = &json["entries"];
  } else {
    return true;
  }
  for (const auto& item : *plugins) {
    if (!item.is_object()) {
      if (error) {
        *error = "allowlist plugin entries must be objects.";
      }
      return false;
    }
    PluginAllowlistEntry entry;
    entry.id = trim_copy(json_string(item, "id"));
    entry.file_name = trim_copy(json_string(item, "fileName"));
    if (entry.file_name.empty()) {
      entry.file_name = trim_copy(json_string(item, "file_name"));
    }
    entry.kind = ascii_lower(trim_copy(json_string(item, "kind")));
    entry.sha256 = ascii_lower(trim_copy(json_string(item, "sha256")));
    entry.url = trim_copy(json_string(item, "url"));
    entry.source = ascii_lower(trim_copy(json_string(item, "source")));
    if (!valid_id(entry.id)) {
      if (error) {
        *error = "allowlist id must be 1-64 letters, digits, '_' or '-'.";
      }
      return false;
    }
    std::string sanitized;
    if (!sanitize_plugin_file_name(entry.file_name, &sanitized, error)) {
      return false;
    }
    entry.file_name = sanitized;
    const std::string inferred = kind_from_file_name(entry.file_name);
    if (entry.kind.empty()) {
      entry.kind = inferred;
    }
    if (entry.kind != inferred) {
      if (error) {
        *error = "allowlist kind does not match fileName extension.";
      }
      return false;
    }
    if (entry.source.empty()) {
      entry.source = entry.url.empty() ? "inbox" : "url";
    }
    if (entry.source != "inbox" && entry.source != "url" && entry.source != "reapack") {
      if (error) {
        *error = "allowlist source must be inbox, url, or reapack.";
      }
      return false;
    }
    if (!entry.url.empty() && !is_pinned_https_url(entry.url, error)) {
      return false;
    }
    if (!entry.sha256.empty() && entry.sha256.size() != 64) {
      if (error) {
        *error = "allowlist sha256 must be 64 hex characters.";
      }
      return false;
    }
    if (!entry.url.empty() && entry.sha256.empty()) {
      if (error) {
        *error = "allowlist url entries require sha256.";
      }
      return false;
    }
    out->entries.push_back(std::move(entry));
  }
  return true;
}

bool load_plugin_allowlist(const std::filesystem::path& path, PluginAllowlist* out, std::string* error) {
  std::ifstream in(path);
  if (!in) {
    if (error) {
      *error = "allowlist file is missing.";
    }
    return false;
  }
  nlohmann::json json;
  try {
    in >> json;
  } catch (const std::exception& exc) {
    if (error) {
      *error = std::string("allowlist JSON is invalid: ") + exc.what();
    }
    return false;
  }
  return parse_plugin_allowlist(json, out, error);
}

const PluginAllowlistEntry* find_allowlist_entry(const PluginAllowlist& list, const std::string& id,
                                                 const std::string& file_name) {
  const std::string want_id = trim_copy(id);
  const std::string want_file = trim_copy(file_name);
  for (const auto& entry : list.entries) {
    if (!want_id.empty() && entry.id == want_id) {
      return &entry;
    }
  }
  if (!want_file.empty()) {
    for (const auto& entry : list.entries) {
      if (entry.file_name == want_file) {
        return &entry;
      }
    }
  }
  return nullptr;
}

std::string sha256_hex_file(const std::filesystem::path& path, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error) {
      *error = "could not read file for sha256.";
    }
    return {};
  }
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (bytes.size() > kMaxPluginDownloadBytes) {
    if (error) {
      *error = "file exceeds 64MiB.";
    }
    return {};
  }
  return sha256_hex(bytes.data(), bytes.size());
}

bool copy_plugin_file(const std::filesystem::path& src, const std::filesystem::path& dest, std::string* error) {
  std::error_code ec;
  std::filesystem::create_directories(dest.parent_path(), ec);
  if (ec) {
    if (error) {
      *error = "could not create destination directory: " + ec.message();
    }
    return false;
  }
  std::filesystem::copy_file(src, dest, std::filesystem::copy_options::overwrite_existing, ec);
  if (ec) {
    if (error) {
      *error = "could not copy plugin file: " + ec.message();
    }
    return false;
  }
  return true;
}

bool ensure_vst_search_path(const std::filesystem::path& resource, const std::filesystem::path& vst_dir,
                            bool* changed, std::string* error) {
  if (changed) {
    *changed = false;
  }
  const auto ini = resource / "reaper.ini";
  std::ifstream in(ini);
  if (!in) {
    if (error) {
      *error = "reaper.ini was not found; VST path was not updated. Restart REAPER after adding the folder in Preferences.";
    }
    return false;
  }
  std::ostringstream body;
  body << in.rdbuf();
  std::string text = body.str();
  const std::string needle = vst_dir.string();
  if (ascii_lower(text).find(ascii_lower(needle)) != std::string::npos) {
    return true;
  }
  const char* keys[] = {"vstpath64=", "vstpath="};
  bool patched = false;
  for (const char* key : keys) {
    const auto pos = ascii_lower(text).find(key);
    if (pos == std::string::npos) {
      continue;
    }
    auto line_end = text.find('\n', pos);
    if (line_end == std::string::npos) {
      line_end = text.size();
    }
    if (line_end > 0 && text[line_end - 1] == '\r') {
      --line_end;
    }
    std::string line = text.substr(pos, line_end - pos);
    if (!line.empty() && line.back() != ';' && line.back() != '=') {
      line.push_back(';');
    }
    line += needle;
    text.replace(pos, line_end - pos, line);
    patched = true;
    break;
  }
  if (!patched) {
    if (text.empty() || text.back() != '\n') {
      text.push_back('\n');
    }
    text += "vstpath64=";
    text += needle;
    text += "\n";
    patched = true;
  }
  std::ofstream out(ini, std::ios::binary | std::ios::trunc);
  if (!out) {
    if (error) {
      *error = "could not write reaper.ini.";
    }
    return false;
  }
  out << text;
  if (changed) {
    *changed = true;
  }
  return true;
}

nlohmann::json allowlist_entry_status_json(const PluginAllowlistEntry& entry, bool inbox_present, bool installed,
                                           bool visible) {
  return {
      {"id", entry.id},
      {"fileName", entry.file_name},
      {"kind", entry.kind},
      {"hasUrl", !entry.url.empty()},
      {"hasSha256", !entry.sha256.empty()},
      {"source", entry.source},
      {"inboxPresent", inbox_present},
      {"installed", installed},
      {"visible", visible},
  };
}

}  // namespace rpos
