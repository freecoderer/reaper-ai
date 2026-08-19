#include "plugins/install.h"
#include "utility/sha256.h"

#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
      return 1;                                                                     \
    }                                                                               \
  } while (0)

int main() {
  const std::string abc_hash = rpos::sha256_hex("abc", 3);
  CHECK(rpos::sha256_hex_equal(abc_hash, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));

  CHECK(rpos::looks_like_url("https://example.com/a.jsfx"));
  CHECK(!rpos::looks_like_url("allowlist_passthrough.jsfx"));

  std::string error;
  CHECK(rpos::is_pinned_https_url("https://example.com/plugins/a.jsfx", &error));
  CHECK(!rpos::is_pinned_https_url("http://example.com/a.jsfx", &error));
  CHECK(!rpos::is_pinned_https_url("https://user:pass@example.com/a.jsfx", &error));

  std::string name;
  CHECK(rpos::sanitize_plugin_file_name("allowlist_passthrough.jsfx", &name, &error));
  CHECK(name == "allowlist_passthrough.jsfx");
  CHECK(!rpos::sanitize_plugin_file_name("../evil.jsfx", &name, &error));
  CHECK(!rpos::sanitize_plugin_file_name("setup.exe", &name, &error));
  CHECK(!rpos::sanitize_plugin_file_name("C:\\abs\\plugin.vst3", &name, &error));

  nlohmann::json json = {
      {"plugins",
       nlohmann::json::array(
           {{{"id", "allowlist_passthrough"},
             {"fileName", "allowlist_passthrough.jsfx"},
             {"kind", "jsfx"}}})}};
  rpos::PluginAllowlist list;
  CHECK(rpos::parse_plugin_allowlist(json, &list, &error));
  CHECK(list.entries.size() == 1);
  CHECK(rpos::find_allowlist_entry(list, "allowlist_passthrough", "") != nullptr);

  nlohmann::json bad_url = {
      {"plugins", nlohmann::json::array({{{"id", "x"}, {"fileName", "x.jsfx"}, {"url", "https://example.com/x.jsfx"}}})}};
  CHECK(!rpos::parse_plugin_allowlist(bad_url, &list, &error));

  nlohmann::json ok_url = {{"plugins", nlohmann::json::array({{{"id", "x"},
                                                               {"fileName", "x.jsfx"},
                                                               {"url", "https://example.com/x.jsfx"},
                                                               {"sha256", abc_hash}}})}};
  CHECK(rpos::parse_plugin_allowlist(ok_url, &list, &error));

  const auto tmp = std::filesystem::temp_directory_path() / "reaper-ai-plugin-install-test";
  std::filesystem::remove_all(tmp);
  const auto src = tmp / "src" / "allowlist_passthrough.jsfx";
  const auto dest = tmp / "dest" / "allowlist_passthrough.jsfx";
  std::filesystem::create_directories(src.parent_path());
  {
    std::ofstream out(src);
    out << "desc:test\n@sample\n";
  }
  CHECK(rpos::copy_plugin_file(src, dest, &error));
  CHECK(std::filesystem::exists(dest));
  const std::string hashed = rpos::sha256_hex_file(src, &error);
  CHECK(hashed.size() == 64);
  std::filesystem::remove_all(tmp);

  std::printf("plugin_install_tests: ok\n");
  return 0;
}
