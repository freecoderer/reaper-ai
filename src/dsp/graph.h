#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace rpos {

inline constexpr int kDspMaxNodes = 32;
inline constexpr int kDspMaxConnections = 64;
inline constexpr int kDspMaxMacros = 16;
inline constexpr int kDspMaxModulations = 32;
inline constexpr int kDspMaxSidechains = 8;
inline constexpr int kDspCpuBudget = 20;
inline constexpr double kDspMaxFeedback = 0.95;
inline constexpr double kDspMaxDelayMs = 2000.0;
inline constexpr double kDspMinDelayMs = 0.1;

struct DspParam {
  std::string name;
  double value = 0.0;
};

struct DspNode {
  std::string id;
  std::string type;
  std::vector<DspParam> parameters;
};

struct DspConnection {
  std::string from;
  std::string to;
  std::string kind = "audio";
};

struct DspMacro {
  std::string name;
  double min = 0.0;
  double max = 1.0;
  double default_value = 0.5;
  bool automatable = true;
  std::vector<std::string> mapping;
};

struct DspModulation {
  std::string source;
  std::string target;
  double depth = 0.0;
  bool bipolar = false;
};

struct DspSidechain {
  std::string id;
  std::string role;
  std::string binding;
};

struct DspGraph {
  std::string id;
  std::string name;
  int version = 1;
  double wet_dry = 1.0;
  bool heavy = false;
  std::vector<DspNode> nodes;
  std::vector<DspConnection> connections;
  std::vector<DspMacro> macros;
  std::vector<DspModulation> modulations;
  std::vector<DspSidechain> sidechains;
};

struct DspIssue {
  std::string code;
  std::string message;
  std::string path;
};

struct DspValidation {
  bool ok = false;
  std::string error;
  std::vector<DspIssue> errors;
  std::vector<DspIssue> warnings;
  std::string graph_id;
  std::string name;
  int node_count = 0;
  int connection_count = 0;
  int cpu_weight = 0;
};

const char* canonical_dsp_node_type(const std::string& type);
bool dsp_node_is_control(const std::string& type);
bool dsp_node_breaks_cycle(const std::string& type);
bool dsp_node_has_param(const std::string& type, const std::string& param);
double dsp_node_param_value(const DspNode& node, const char* name, double fallback);
bool dsp_param_range(const std::string& type, const std::string& param, double* min, double* max);
std::string dsp_graph_slug(const DspGraph& graph);
int dsp_sidechain_index(const DspGraph& graph, const std::string& id);
bool parse_dsp_graph(const nlohmann::json& in, DspGraph* out, std::string* error);
DspValidation validate_dsp_graph(const DspGraph& graph);
DspValidation validate_dsp_graph_json(const nlohmann::json& in);
nlohmann::json dsp_validation_json(const DspValidation& validation);

}  // namespace rpos
