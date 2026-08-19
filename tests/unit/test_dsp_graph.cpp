#include "dsp/graph.h"
#include "dsp/jsfx.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

namespace {

nlohmann::json load_fixture(const char* name) {
  std::filesystem::path path = std::filesystem::path(RPOS_FIXTURE_DIR) / name;
  std::ifstream in(path);
  if (!in) {
    std::fprintf(stderr, "missing fixture %s\n", path.string().c_str());
    return nlohmann::json();
  }
  return nlohmann::json::parse(in);
}

bool has_code(const rpos::DspValidation& v, const char* code) {
  for (const rpos::DspIssue& issue : v.errors) {
    if (issue.code == code) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  CHECK(rpos::canonical_dsp_node_type("delay") != nullptr);
  CHECK(rpos::canonical_dsp_node_type("quantum_reverb") == nullptr);
  CHECK(rpos::dsp_node_breaks_cycle("delay"));
  CHECK(!rpos::dsp_node_breaks_cycle("gain"));

  const rpos::DspValidation melting = rpos::validate_dsp_graph_json(load_fixture("pass_melting_echo.json"));
  CHECK(melting.ok);
  CHECK(melting.node_count == 4);
  const nlohmann::json melting_json = rpos::dsp_validation_json(melting);
  CHECK(melting_json["ok"] == true);
  CHECK(melting_json["emittedJsfx"] == false);
  CHECK(!melting_json.contains("jsfx"));
  CHECK(!melting_json.contains("eel"));
  CHECK(!melting_json.contains("cpp"));

  const rpos::DspValidation delay_cycle = rpos::validate_dsp_graph_json(load_fixture("pass_delay_cycle.json"));
  CHECK(delay_cycle.ok);

  const rpos::DspValidation unknown = rpos::validate_dsp_graph_json(load_fixture("fail_unknown_type.json"));
  CHECK(!unknown.ok);
  CHECK(has_code(unknown, "UNKNOWN_TYPE"));

  const rpos::DspValidation cycle = rpos::validate_dsp_graph_json(load_fixture("fail_silent_cycle.json"));
  CHECK(!cycle.ok);
  CHECK(has_code(cycle, "CYCLE"));

  const rpos::DspValidation hot = rpos::validate_dsp_graph_json(load_fixture("fail_feedback_cap.json"));
  CHECK(!hot.ok);
  CHECK(has_code(hot, "PARAM_RANGE"));

  const rpos::DspValidation long_delay = rpos::validate_dsp_graph_json(load_fixture("fail_delay_too_long.json"));
  CHECK(!long_delay.ok);
  CHECK(has_code(long_delay, "PARAM_RANGE"));

  const rpos::DspValidation no_out = rpos::validate_dsp_graph_json(load_fixture("fail_no_output.json"));
  CHECK(!no_out.ok);
  CHECK(has_code(no_out, "IO"));

  const rpos::DspValidation macro = rpos::validate_dsp_graph_json(load_fixture("fail_bad_macro.json"));
  CHECK(!macro.ok);
  CHECK(has_code(macro, "TARGET"));

  const rpos::DspValidation dup = rpos::validate_dsp_graph_json(load_fixture("fail_duplicate_ids.json"));
  CHECK(!dup.ok);
  CHECK(has_code(dup, "DUP_ID"));

  const rpos::DspValidation sneaky = rpos::validate_dsp_graph_json(load_fixture("fail_jsfx_field.json"));
  CHECK(!sneaky.ok);
  CHECK(has_code(sneaky, "PARSE"));

  const rpos::DspValidation orphan = rpos::validate_dsp_graph_json(load_fixture("fail_disconnected.json"));
  CHECK(!orphan.ok);
  CHECK(has_code(orphan, "DISCONNECTED"));

  const rpos::JsfxCompile melting_fx = rpos::compile_dsp_graph_json_to_jsfx(load_fixture("pass_melting_echo.json"));
  CHECK(melting_fx.ok);
  CHECK(melting_fx.source.find("desc:Melting Echo") != std::string::npos);
  CHECK(melting_fx.source.find("@sample") != std::string::npos);
  CHECK(melting_fx.source.find("slider") != std::string::npos);
  CHECK(melting_fx.source.find("Melt") != std::string::npos);
  CHECK(melting_fx.source.find("Instability") != std::string::npos);
  CHECK(melting_fx.source.find("file_open") == std::string::npos);
  CHECK(melting_fx.source.find("execute(") == std::string::npos);
  CHECK(melting_fx.slug == "melting_echo");
  CHECK(!melting_fx.hash.empty());
  bool has_instability = false;
  for (const rpos::JsfxSlider& slot : melting_fx.sliders) {
    if (slot.name == "Instability") {
      has_instability = true;
    }
  }
  CHECK(has_instability);

  const rpos::JsfxCompile again = rpos::compile_dsp_graph_json_to_jsfx(load_fixture("pass_melting_echo.json"));
  CHECK(again.hash == melting_fx.hash);

  const rpos::JsfxCompile cycle_fx = rpos::compile_dsp_graph_json_to_jsfx(load_fixture("pass_delay_cycle.json"));
  CHECK(cycle_fx.ok);
  CHECK(cycle_fx.source.find("@sample") != std::string::npos);

  const rpos::JsfxCompile unknown_fx = rpos::compile_dsp_graph_json_to_jsfx(load_fixture("fail_unknown_type.json"));
  CHECK(!unknown_fx.ok);

  CHECK(rpos::dsp_intent_has_preset("dark_tape_delay"));
  const nlohmann::json preset = rpos::preset_dsp_graph_json("dark_tape_delay");
  CHECK(preset.is_object());
  CHECK(preset.value("name", "") == "Melting Echo");
  const rpos::JsfxCompile preset_fx = rpos::compile_dsp_graph_json_to_jsfx(preset);
  CHECK(preset_fx.ok);

  nlohmann::json sidechain = load_fixture("pass_melting_echo.json");
  nlohmann::json side = nlohmann::json::object();
  side["id"] = "side_kick";
  side["role"] = "generic";
  sidechain["sidechains"] = nlohmann::json::array({side});
  const rpos::DspValidation side_ok = rpos::validate_dsp_graph_json(sidechain);
  CHECK(side_ok.ok);
  const rpos::JsfxCompile side_fx = rpos::compile_dsp_graph_json_to_jsfx(sidechain);
  CHECK(side_fx.ok);
  CHECK(side_fx.sidechain_count == 1);
  CHECK(side_fx.source.find("in_pin:sidechain") != std::string::npos);
  CHECK(side_fx.source.find("spl2") != std::string::npos);

  CHECK(rpos::dsp_intent_has_preset("darken_on_kick"));
  const nlohmann::json kick = rpos::preset_dsp_graph_json("darken_on_kick");
  CHECK(kick.is_object());
  CHECK(kick.value("name", "") == "Kick Darken");
  const rpos::DspValidation kick_ok = rpos::validate_dsp_graph_json(kick);
  CHECK(kick_ok.ok);
  const rpos::JsfxCompile kick_fx = rpos::compile_dsp_graph_json_to_jsfx(kick);
  CHECK(kick_fx.ok);
  CHECK(kick_fx.sidechain_count == 1);
  CHECK(kick_fx.source.find("desc:Kick Darken") != std::string::npos);
  CHECK(kick_fx.source.find("@sample") != std::string::npos);
  CHECK(kick_fx.source.find("spl2") != std::string::npos);
  CHECK(kick_fx.source.find("env_1") != std::string::npos);
  CHECK(kick_fx.source.find("-0.75") != std::string::npos);
  CHECK(kick_fx.source.find("file_open") == std::string::npos);
  CHECK(kick_fx.source.find("execute(") == std::string::npos);
  CHECK(kick_fx.slug == "kick_darken");

  const rpos::JsfxCompile kick_file = rpos::compile_dsp_graph_json_to_jsfx(load_fixture("pass_kick_darken.json"));
  CHECK(kick_file.ok);
  CHECK(kick_file.hash == kick_fx.hash);

  nlohmann::json side_audio = load_fixture("pass_kick_darken.json");
  for (auto& conn : side_audio["connections"]) {
    if (conn.is_object() && conn.value("from", "") == "side_kick") {
      conn["to"] = "filter_1";
    }
  }
  const rpos::DspValidation bad_side = rpos::validate_dsp_graph_json(side_audio);
  CHECK(!bad_side.ok);
  CHECK(has_code(bad_side, "SIDE_TARGET"));

  std::printf("dsp_graph_tests: ok\n");
  return 0;
}
