#include "plugins/capabilities.h"

#include <cstdio>
#include <string>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

int main() {
  const std::string reaeq_id = rpos::make_plugin_id("vst:reaeq.dll");
  CHECK(reaeq_id.rfind("plugin_", 0) == 0);
  CHECK(reaeq_id.size() == 7 + 16);
  CHECK(rpos::make_plugin_id("vst:reaeq.dll") == reaeq_id);
  CHECK(rpos::make_plugin_id("vst:reacomp.dll") != reaeq_id);

  CHECK(rpos::plugin_short_name("VST: ReaEQ (Cockos)") == "ReaEQ");
  CHECK(rpos::plugin_vendor_from_name("VST: ReaEQ (Cockos)") == "Cockos");
  CHECK(rpos::plugin_type_from_label("VST: ReaEQ (Cockos)", "vst:reaeq.dll") == "vst");
  CHECK(rpos::plugin_type_from_label("VST3: Something (Vendor)", "") == "vst3");
  CHECK(rpos::plugin_type_from_label("JS: delay/delay", "JS:delay/delay") == "js");
  CHECK(rpos::plugin_short_name("JS: delay/delay") == "delay/delay");
  CHECK(rpos::plugin_type_from_label("Video processor", "Video processor") == "video");
  CHECK(rpos::plugin_type_from_label("Container", "Container") == "container");

  const auto reaeq = rpos::describe_plugin("VST: ReaEQ (Cockos)", "vst:reaeq.dll");
  CHECK(reaeq.short_name == "ReaEQ");
  CHECK(reaeq.vendor == "Cockos");
  CHECK(reaeq.type == "vst");
  CHECK(!reaeq.capabilities.empty());
  bool has_eq = false;
  for (const std::string& tag : reaeq.capabilities) {
    if (tag == "eq") {
      has_eq = true;
    }
  }
  CHECK(has_eq);
  CHECK(rpos::plugin_matches_query(reaeq, "reaeq"));
  CHECK(rpos::plugin_matches_query(reaeq, "Cockos"));
  CHECK(rpos::plugin_matches_query(reaeq, "eq"));
  CHECK(!rpos::plugin_matches_query(reaeq, "valhalla"));

  const auto reverb = rpos::describe_plugin("VST: ReaVerbate (Cockos)", "");
  bool has_reverb = false;
  for (const std::string& tag : reverb.capabilities) {
    if (tag == "reverb") {
      has_reverb = true;
    }
  }
  CHECK(has_reverb);

  const auto delay = rpos::describe_plugin("JS: delay/delay", "JS:delay/delay");
  bool has_delay = false;
  for (const std::string& tag : delay.capabilities) {
    if (tag == "delay") {
      has_delay = true;
    }
  }
  CHECK(has_delay);

  CHECK(rpos::plugin_has_capability(reaeq, "eq"));
  CHECK(!rpos::plugin_has_capability(reaeq, "reverb"));

  const auto unknown = rpos::describe_plugin("VST: Completely Unique Widget (Acme)", "vst:widget.dll");
  CHECK(unknown.capabilities.empty());
  CHECK(unknown.vendor == "Acme");

  std::printf("plugin_tests: ok\n");
  return 0;
}
