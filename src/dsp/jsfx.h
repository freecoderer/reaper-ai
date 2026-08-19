#pragma once

#include "dsp/graph.h"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace rpos {

struct JsfxSlider {
  int index = 1;
  std::string name;
  double min = 0.0;
  double max = 1.0;
  double default_value = 0.5;
  std::vector<std::string> mapping;
};

struct JsfxCompile {
  bool ok = false;
  std::string error;
  DspValidation validation;
  std::string source;
  std::string hash;
  std::string slug;
  std::string desc;
  std::string relative_path;
  std::vector<JsfxSlider> sliders;
  int sidechain_count = 0;
};

nlohmann::json preset_dsp_graph_json(const std::string& intent);
bool dsp_intent_has_preset(const std::string& intent);
JsfxCompile compile_dsp_graph_to_jsfx(const DspGraph& graph);
JsfxCompile compile_dsp_graph_json_to_jsfx(const nlohmann::json& in);

}  // namespace rpos
