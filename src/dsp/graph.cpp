#include "dsp/graph.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rpos {
namespace {

constexpr int kMaxGraphJsonBytes = 65536;

struct ParamSpec {
  const char* name;
  double min;
  double max;
  bool required;
};

struct NodeSpec {
  const char* type;
  bool control;
  bool breaks_cycle;
  int cpu;
  const ParamSpec* params;
  int param_count;
};

const ParamSpec kGainParams[] = {{"gainDb", -60.0, 24.0, true}};
const ParamSpec kPanParams[] = {{"pan", -1.0, 1.0, true}};
const ParamSpec kDelayParams[] = {{"timeMs", kDspMinDelayMs, kDspMaxDelayMs, true},
                                  {"feedback", 0.0, kDspMaxFeedback, false}};
const ParamSpec kFeedbackParams[] = {{"gain", 0.0, kDspMaxFeedback, true}};
const ParamSpec kLowpassParams[] = {{"cutoffHz", 20.0, 20000.0, true}, {"q", 0.1, 8.0, false}};
const ParamSpec kHighpassParams[] = {{"cutoffHz", 20.0, 20000.0, true}, {"q", 0.1, 8.0, false}};
const ParamSpec kPeakingParams[] = {{"freqHz", 20.0, 20000.0, true},
                                    {"gainDb", -24.0, 24.0, true},
                                    {"q", 0.1, 8.0, false}};
const ParamSpec kSatParams[] = {{"amount", 0.0, 1.0, true}};
const ParamSpec kClipParams[] = {{"thresholdDb", -24.0, 0.0, true}};
const ParamSpec kCompParams[] = {{"thresholdDb", -60.0, 0.0, true},
                                 {"ratio", 1.0, 20.0, true},
                                 {"attackMs", 0.1, 100.0, false},
                                 {"releaseMs", 1.0, 1000.0, false}};
const ParamSpec kLimitParams[] = {{"ceilingDb", -24.0, 0.0, true}};
const ParamSpec kGateParams[] = {{"thresholdDb", -80.0, 0.0, true}};
const ParamSpec kLfoParams[] = {{"rateHz", 0.01, 20.0, true},
                                {"depth", 0.0, 1.0, true},
                                {"bipolar", 0.0, 1.0, false}};
const ParamSpec kEnvParams[] = {{"attackMs", 0.1, 200.0, true}, {"releaseMs", 1.0, 2000.0, true}};
const ParamSpec kPitchModParams[] = {{"depthCents", 0.0, 100.0, true}, {"rateHz", 0.01, 20.0, true}};
const ParamSpec kChorusParams[] = {{"rateHz", 0.01, 8.0, true},
                                   {"depthMs", 0.1, 20.0, true},
                                   {"mix", 0.0, 1.0, false}};

const NodeSpec kNodes[] = {
    {"gain", false, false, 1, kGainParams, 1},
    {"pan", false, false, 1, kPanParams, 1},
    {"delay", false, true, 3, kDelayParams, 2},
    {"feedback", false, true, 1, kFeedbackParams, 1},
    {"lowpass", false, false, 1, kLowpassParams, 2},
    {"highpass", false, false, 1, kHighpassParams, 2},
    {"peaking", false, false, 1, kPeakingParams, 3},
    {"saturation", false, false, 1, kSatParams, 1},
    {"waveshape", false, false, 1, kSatParams, 1},
    {"clip", false, false, 1, kClipParams, 1},
    {"compressor", false, false, 2, kCompParams, 4},
    {"limiter", false, false, 2, kLimitParams, 1},
    {"gate", false, false, 2, kGateParams, 1},
    {"lfo", true, false, 1, kLfoParams, 3},
    {"envelope_follower", true, false, 1, kEnvParams, 2},
    {"pitch_modulation", false, true, 1, kPitchModParams, 2},
    {"chorus", false, true, 3, kChorusParams, 3},
};

std::string ascii_lower(std::string value) {
  for (char& c : value) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return value;
}

std::string alnum_lower(const std::string& name) {
  std::string key;
  key.reserve(name.size());
  for (unsigned char c : name) {
    if (std::isalnum(c)) {
      key.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  return key;
}

const NodeSpec* find_spec(const std::string& type) {
  const char* canonical = canonical_dsp_node_type(type);
  if (!canonical) {
    return nullptr;
  }
  for (const NodeSpec& spec : kNodes) {
    if (std::string(spec.type) == canonical) {
      return &spec;
    }
  }
  return nullptr;
}

const ParamSpec* find_param_spec(const NodeSpec& spec, const std::string& name) {
  for (int i = 0; i < spec.param_count; ++i) {
    if (spec.params[i].name == name) {
      return &spec.params[i];
    }
  }
  return nullptr;
}

const DspNode* find_node(const DspGraph& graph, const std::string& id) {
  for (const DspNode& node : graph.nodes) {
    if (node.id == id) {
      return &node;
    }
  }
  return nullptr;
}

double node_param(const DspNode& node, const char* name, double fallback) {
  for (const DspParam& param : node.parameters) {
    if (param.name == name) {
      return param.value;
    }
  }
  return fallback;
}

bool valid_id_token(const std::string& id) {
  if (id.empty() || id.size() > 80) {
    return false;
  }
  for (unsigned char c : id) {
    if (!(std::isalnum(c) || c == '_' || c == '-')) {
      return false;
    }
  }
  return true;
}

bool is_terminal(const std::string& id) {
  return id == "input" || id == "output";
}

bool is_audio_kind(const std::string& kind) {
  return kind.empty() || kind == "audio";
}

const char* const kForbiddenKeys[] = {"jsfx", "eel", "cpp", "c++", "code",
                                      "pluginSource", "generatedSource", "shader"};

bool has_forbidden_key(const nlohmann::json& object, std::string* found) {
  if (!object.is_object()) {
    return false;
  }
  for (auto it = object.begin(); it != object.end(); ++it) {
    const std::string key = alnum_lower(it.key());
    for (const char* forbidden : kForbiddenKeys) {
      if (key == alnum_lower(forbidden)) {
        if (found) {
          *found = it.key();
        }
        return true;
      }
    }
    if (it.value().is_object() && has_forbidden_key(it.value(), found)) {
      return true;
    }
    if (it.value().is_array()) {
      for (const auto& item : it.value()) {
        if (item.is_object() && has_forbidden_key(item, found)) {
          return true;
        }
      }
    }
  }
  return false;
}

void add_error(DspValidation* out, const char* code, const std::string& message, const std::string& path) {
  DspIssue issue;
  issue.code = code;
  issue.message = message;
  issue.path = path;
  out->errors.push_back(std::move(issue));
  if (out->error.empty()) {
    out->error = message;
  }
}

bool parse_connection(const nlohmann::json& item, DspConnection* out, std::string* error) {
  if (item.is_array() && item.size() == 2 && item[0].is_string() && item[1].is_string()) {
    out->from = item[0].get<std::string>();
    out->to = item[1].get<std::string>();
    out->kind = "audio";
    return true;
  }
  if (!item.is_object()) {
    if (error) {
      *error = "connection must be [from, to] or an object.";
    }
    return false;
  }
  if (!item.contains("from") || !item["from"].is_string() || !item.contains("to") || !item["to"].is_string()) {
    if (error) {
      *error = "connection requires string from and to.";
    }
    return false;
  }
  out->from = item["from"].get<std::string>();
  out->to = item["to"].get<std::string>();
  if (item.contains("kind") && item["kind"].is_string()) {
    out->kind = ascii_lower(item["kind"].get<std::string>());
  } else {
    out->kind = "audio";
  }
  return true;
}

bool parse_macro(const nlohmann::json& item, DspMacro* out, std::string* error) {
  if (!item.is_object() || !item.contains("name") || !item["name"].is_string()) {
    if (error) {
      *error = "macro requires a name.";
    }
    return false;
  }
  out->name = item["name"].get<std::string>();
  if (item.contains("min") && item["min"].is_number()) {
    out->min = item["min"].get<double>();
  }
  if (item.contains("max") && item["max"].is_number()) {
    out->max = item["max"].get<double>();
  }
  if (item.contains("default") && item["default"].is_number()) {
    out->default_value = item["default"].get<double>();
  }
  if (item.contains("automatable") && item["automatable"].is_boolean()) {
    out->automatable = item["automatable"].get<bool>();
  }
  if (item.contains("mapping") && item["mapping"].is_array()) {
    for (const auto& mapped : item["mapping"]) {
      if (mapped.is_string()) {
        out->mapping.push_back(mapped.get<std::string>());
      } else if (mapped.is_object() && mapped.contains("target") && mapped["target"].is_string()) {
        out->mapping.push_back(mapped["target"].get<std::string>());
      } else {
        if (error) {
          *error = "macro mapping entries must be node.param strings.";
        }
        return false;
      }
    }
  }
  return true;
}

void collect_cycle(const std::map<std::string, std::vector<std::string>>& adj, const std::string& start,
                   std::set<std::string>* seen) {
  std::vector<std::string> stack = {start};
  while (!stack.empty()) {
    const std::string cur = stack.back();
    stack.pop_back();
    if (!seen->insert(cur).second) {
      continue;
    }
    auto it = adj.find(cur);
    if (it == adj.end()) {
      continue;
    }
    for (const std::string& next : it->second) {
      stack.push_back(next);
    }
  }
}

bool scc_has_cycle(const std::vector<std::string>& members,
                   const std::map<std::string, std::vector<std::string>>& adj) {
  if (members.size() > 1) {
    return true;
  }
  if (members.empty()) {
    return false;
  }
  auto it = adj.find(members[0]);
  if (it == adj.end()) {
    return false;
  }
  return std::find(it->second.begin(), it->second.end(), members[0]) != it->second.end();
}

// Tarjan SCC.
void strongconnect(const std::string& v, const std::map<std::string, std::vector<std::string>>& adj,
                   std::map<std::string, int>* index, std::map<std::string, int>* low,
                   std::vector<std::string>* stack, std::set<std::string>* onstack, int* next_index,
                   std::vector<std::vector<std::string>>* sccs) {
  (*index)[v] = *next_index;
  (*low)[v] = *next_index;
  ++(*next_index);
  stack->push_back(v);
  onstack->insert(v);
  auto it = adj.find(v);
  if (it != adj.end()) {
    for (const std::string& w : it->second) {
      if (!index->count(w)) {
        strongconnect(w, adj, index, low, stack, onstack, next_index, sccs);
        (*low)[v] = (std::min)((*low)[v], (*low)[w]);
      } else if (onstack->count(w)) {
        (*low)[v] = (std::min)((*low)[v], (*index)[w]);
      }
    }
  }
  if ((*low)[v] == (*index)[v]) {
    std::vector<std::string> component;
    while (true) {
      const std::string w = stack->back();
      stack->pop_back();
      onstack->erase(w);
      component.push_back(w);
      if (w == v) {
        break;
      }
    }
    sccs->push_back(std::move(component));
  }
}

std::vector<std::vector<std::string>> strongly_connected(
    const std::map<std::string, std::vector<std::string>>& adj, const std::vector<std::string>& nodes) {
  std::map<std::string, int> index;
  std::map<std::string, int> low;
  std::vector<std::string> stack;
  std::set<std::string> onstack;
  std::vector<std::vector<std::string>> sccs;
  int next_index = 0;
  for (const std::string& node : nodes) {
    if (!index.count(node)) {
      strongconnect(node, adj, &index, &low, &stack, &onstack, &next_index, &sccs);
    }
  }
  return sccs;
}

void dfs_reach(const std::map<std::string, std::vector<std::string>>& adj, const std::string& start,
               std::set<std::string>* seen) {
  collect_cycle(adj, start, seen);
}

}  // namespace

const char* canonical_dsp_node_type(const std::string& type) {
  const std::string key = alnum_lower(type);
  if (key == "gain") {
    return "gain";
  }
  if (key == "pan") {
    return "pan";
  }
  if (key == "delay") {
    return "delay";
  }
  if (key == "feedback") {
    return "feedback";
  }
  if (key == "lowpass" || key == "lpf") {
    return "lowpass";
  }
  if (key == "highpass" || key == "hpf") {
    return "highpass";
  }
  if (key == "peaking" || key == "eq" || key == "peak") {
    return "peaking";
  }
  if (key == "saturation" || key == "saturate") {
    return "saturation";
  }
  if (key == "waveshape" || key == "waveshaping") {
    return "waveshape";
  }
  if (key == "clip" || key == "clipping") {
    return "clip";
  }
  if (key == "compressor" || key == "compress" || key == "compression") {
    return "compressor";
  }
  if (key == "limiter" || key == "limit" || key == "limiting") {
    return "limiter";
  }
  if (key == "gate" || key == "gating") {
    return "gate";
  }
  if (key == "lfo") {
    return "lfo";
  }
  if (key == "envelopefollower" || key == "envfollower") {
    return "envelope_follower";
  }
  if (key == "pitchmodulation" || key == "pitchmod") {
    return "pitch_modulation";
  }
  if (key == "chorus") {
    return "chorus";
  }
  return nullptr;
}

bool dsp_node_is_control(const std::string& type) {
  const NodeSpec* spec = find_spec(type);
  return spec && spec->control;
}

bool dsp_node_breaks_cycle(const std::string& type) {
  const NodeSpec* spec = find_spec(type);
  return spec && spec->breaks_cycle;
}

bool dsp_node_has_param(const std::string& type, const std::string& param) {
  const NodeSpec* spec = find_spec(type);
  return spec && find_param_spec(*spec, param);
}

double dsp_node_param_value(const DspNode& node, const char* name, double fallback) {
  return node_param(node, name, fallback);
}

bool dsp_param_range(const std::string& type, const std::string& param, double* min, double* max) {
  const NodeSpec* spec = find_spec(type);
  if (!spec) {
    return false;
  }
  const ParamSpec* ps = find_param_spec(*spec, param);
  if (!ps) {
    return false;
  }
  if (min) {
    *min = ps->min;
  }
  if (max) {
    *max = ps->max;
  }
  return true;
}

std::string dsp_graph_slug(const DspGraph& graph) {
  const std::string& src = graph.name.empty() ? graph.id : graph.name;
  std::string slug;
  slug.reserve(src.size());
  for (unsigned char c : src) {
    if (std::isalnum(c)) {
      slug.push_back(static_cast<char>(std::tolower(c)));
    } else if ((c == ' ' || c == '-' || c == '_') && !slug.empty() && slug.back() != '_') {
      slug.push_back('_');
    }
  }
  while (!slug.empty() && slug.back() == '_') {
    slug.pop_back();
  }
  if (slug.empty()) {
    slug = "generated";
  }
  if (slug.size() > 48) {
    slug.resize(48);
  }
  return slug;
}

int dsp_sidechain_index(const DspGraph& graph, const std::string& id) {
  for (int i = 0; i < static_cast<int>(graph.sidechains.size()); ++i) {
    if (graph.sidechains[static_cast<std::size_t>(i)].id == id) {
      return i;
    }
  }
  return -1;
}

bool parse_dsp_graph(const nlohmann::json& in, DspGraph* out, std::string* error) {
  if (!out) {
    return false;
  }
  *out = DspGraph{};
  if (!in.is_object()) {
    if (error) {
      *error = "DSP graph must be a JSON object.";
    }
    return false;
  }
  const std::string dumped = in.dump();
  if (static_cast<int>(dumped.size()) > kMaxGraphJsonBytes) {
    if (error) {
      *error = "DSP graph JSON exceeds 64KiB.";
    }
    return false;
  }
  std::string forbidden;
  if (has_forbidden_key(in, &forbidden)) {
    if (error) {
      *error = "DSP graph must not contain executable source field '" + forbidden + "'.";
    }
    return false;
  }
  if (in.contains("type") && in["type"].is_string()) {
    const std::string type = ascii_lower(in["type"].get<std::string>());
    if (type != "effect_graph" && type != "dsp_graph") {
      if (error) {
        *error = "graph type must be effect_graph.";
      }
      return false;
    }
  }
  if (in.contains("id") && in["id"].is_string()) {
    out->id = in["id"].get<std::string>();
  }
  if (in.contains("name") && in["name"].is_string()) {
    out->name = in["name"].get<std::string>();
  }
  if (in.contains("version") && in["version"].is_number_integer()) {
    out->version = in["version"].get<int>();
  }
  if (in.contains("wetDry") && in["wetDry"].is_number()) {
    out->wet_dry = in["wetDry"].get<double>();
  }
  if (in.contains("heavy") && in["heavy"].is_boolean()) {
    out->heavy = in["heavy"].get<bool>();
  }
  if (in.contains("nodes") && in["nodes"].is_array()) {
    for (const auto& item : in["nodes"]) {
      if (!item.is_object() || !item.contains("id") || !item["id"].is_string() || !item.contains("type") ||
          !item["type"].is_string()) {
        if (error) {
          *error = "each node requires string id and type.";
        }
        return false;
      }
      DspNode node;
      node.id = item["id"].get<std::string>();
      node.type = item["type"].get<std::string>();
      if (item.contains("parameters") && item["parameters"].is_object()) {
        for (auto it = item["parameters"].begin(); it != item["parameters"].end(); ++it) {
          if (!it.value().is_number()) {
            if (error) {
              *error = "node parameters must be numeric.";
            }
            return false;
          }
          DspParam param;
          param.name = it.key();
          param.value = it.value().get<double>();
          node.parameters.push_back(param);
        }
      }
      out->nodes.push_back(std::move(node));
    }
  }
  if (in.contains("connections") && in["connections"].is_array()) {
    for (const auto& item : in["connections"]) {
      DspConnection conn;
      if (!parse_connection(item, &conn, error)) {
        return false;
      }
      out->connections.push_back(std::move(conn));
    }
  }
  if (in.contains("macros") && in["macros"].is_array()) {
    for (const auto& item : in["macros"]) {
      DspMacro macro;
      if (!parse_macro(item, &macro, error)) {
        return false;
      }
      out->macros.push_back(std::move(macro));
    }
  }
  if (in.contains("modulations") && in["modulations"].is_array()) {
    for (const auto& item : in["modulations"]) {
      if (!item.is_object() || !item.contains("source") || !item["source"].is_string() ||
          !item.contains("target") || !item["target"].is_string()) {
        if (error) {
          *error = "modulation requires source and target strings.";
        }
        return false;
      }
      DspModulation mod;
      mod.source = item["source"].get<std::string>();
      mod.target = item["target"].get<std::string>();
      if (item.contains("depth") && item["depth"].is_number()) {
        mod.depth = item["depth"].get<double>();
      }
      if (item.contains("bipolar") && item["bipolar"].is_boolean()) {
        mod.bipolar = item["bipolar"].get<bool>();
      }
      out->modulations.push_back(std::move(mod));
    }
  }
  if (in.contains("sidechains") && in["sidechains"].is_array()) {
    for (const auto& item : in["sidechains"]) {
      if (!item.is_object() || !item.contains("id") || !item["id"].is_string() || !item.contains("role") ||
          !item["role"].is_string()) {
        if (error) {
          *error = "sidechain requires id and role.";
        }
        return false;
      }
      DspSidechain side;
      side.id = item["id"].get<std::string>();
      side.role = item["role"].get<std::string>();
      if (item.contains("binding") && item["binding"].is_string()) {
        side.binding = item["binding"].get<std::string>();
      }
      out->sidechains.push_back(std::move(side));
    }
  }
  return true;
}

DspValidation validate_dsp_graph(const DspGraph& graph) {
  DspValidation out;
  out.graph_id = graph.id;
  out.name = graph.name;
  out.node_count = static_cast<int>(graph.nodes.size());
  out.connection_count = static_cast<int>(graph.connections.size());

  if (graph.name.empty() || graph.name.size() > 128) {
    add_error(&out, "NAME", "graph name must be 1-128 characters.", "name");
  }
  if (!graph.id.empty() && !valid_id_token(graph.id)) {
    add_error(&out, "ID", "graph id must be 1-80 [A-Za-z0-9_-] characters.", "id");
  }
  if (graph.version < 1) {
    add_error(&out, "VERSION", "graph version must be >= 1.", "version");
  }
  if (!std::isfinite(graph.wet_dry) || graph.wet_dry < 0.0 || graph.wet_dry > 1.0) {
    add_error(&out, "WET_DRY", "wetDry must be between 0 and 1.", "wetDry");
  }
  if (out.node_count > kDspMaxNodes) {
    add_error(&out, "NODE_CAP", "node count exceeds 32.", "nodes");
  }
  if (out.connection_count > kDspMaxConnections) {
    add_error(&out, "CONN_CAP", "connection count exceeds 64.", "connections");
  }
  if (static_cast<int>(graph.macros.size()) > kDspMaxMacros) {
    add_error(&out, "MACRO_CAP", "macro count exceeds 16.", "macros");
  }
  if (static_cast<int>(graph.modulations.size()) > kDspMaxModulations) {
    add_error(&out, "MOD_CAP", "modulation count exceeds 32.", "modulations");
  }
  if (static_cast<int>(graph.sidechains.size()) > kDspMaxSidechains) {
    add_error(&out, "SIDE_CAP", "sidechain count exceeds 8.", "sidechains");
  }

  std::set<std::string> ids;
  int cpu = 0;
  for (std::size_t i = 0; i < graph.nodes.size(); ++i) {
    const DspNode& node = graph.nodes[i];
    const std::string path = "nodes[" + std::to_string(i) + "]";
    if (!valid_id_token(node.id) || is_terminal(node.id)) {
      add_error(&out, "NODE_ID", "node id '" + node.id + "' is reserved or invalid.", path + ".id");
    }
    if (!ids.insert(node.id).second) {
      add_error(&out, "DUP_ID", "duplicate node id '" + node.id + "'.", path + ".id");
    }
    const NodeSpec* spec = find_spec(node.type);
    if (!spec) {
      add_error(&out, "UNKNOWN_TYPE", "unknown node type '" + node.type + "'.", path + ".type");
      continue;
    }
    cpu += spec->cpu;
    std::set<std::string> seen_params;
    for (const DspParam& param : node.parameters) {
      if (!seen_params.insert(param.name).second) {
        add_error(&out, "DUP_PARAM", "duplicate parameter '" + param.name + "' on " + node.id + ".",
                  path + ".parameters." + param.name);
      }
      const ParamSpec* ps = find_param_spec(*spec, param.name);
      if (!ps) {
        add_error(&out, "UNKNOWN_PARAM", "unknown parameter '" + param.name + "' on " + node.id + ".",
                  path + ".parameters." + param.name);
        continue;
      }
      if (!std::isfinite(param.value) || param.value < ps->min || param.value > ps->max) {
        add_error(&out, "PARAM_RANGE",
                  node.id + "." + param.name + " is outside [" + std::to_string(ps->min) + ", " +
                      std::to_string(ps->max) + "].",
                  path + ".parameters." + param.name);
      }
    }
    for (int p = 0; p < spec->param_count; ++p) {
      if (spec->params[p].required && !seen_params.count(spec->params[p].name)) {
        add_error(&out, "MISSING_PARAM",
                  node.id + " is missing required parameter '" + spec->params[p].name + "'.",
                  path + ".parameters");
      }
    }
  }
  out.cpu_weight = cpu;
  if (cpu > kDspCpuBudget && !graph.heavy) {
    add_error(&out, "HEAVY", "estimated CPU weight exceeds budget; set heavy=true to allow.", "nodes");
  }

  std::set<std::string> side_ids;
  for (std::size_t i = 0; i < graph.sidechains.size(); ++i) {
    const DspSidechain& side = graph.sidechains[i];
    const std::string path = "sidechains[" + std::to_string(i) + "]";
    if (!valid_id_token(side.id) || is_terminal(side.id) || ids.count(side.id) || !side_ids.insert(side.id).second) {
      add_error(&out, "SIDE_ID", "sidechain id '" + side.id + "' is invalid or duplicated.", path + ".id");
    }
    const std::string role = alnum_lower(side.role);
    if (role != "kicktransient" && role != "vocalsibilance" && role != "envelope" && role != "generic") {
      add_error(&out, "SIDE_ROLE", "sidechain role is not bindable.", path + ".role");
    }
  }

  std::map<std::string, std::vector<std::string>> audio_adj;
  std::map<std::string, std::vector<std::string>> audio_rev;
  bool has_from_input = false;
  bool has_to_output = false;
  for (std::size_t i = 0; i < graph.connections.size(); ++i) {
    const DspConnection& conn = graph.connections[i];
    const std::string path = "connections[" + std::to_string(i) + "]";
    if (conn.kind != "audio" && conn.kind != "control" && conn.kind != "sidechain") {
      add_error(&out, "CONN_KIND", "connection kind must be audio, control, or sidechain.", path + ".kind");
    }
    const bool from_side = side_ids.count(conn.from) != 0;
    const bool from_ok = is_terminal(conn.from) || ids.count(conn.from) || from_side;
    const bool to_ok = is_terminal(conn.to) || ids.count(conn.to);
    if (!from_ok) {
      add_error(&out, "MISSING_NODE", "connection from unknown node '" + conn.from + "'.", path + ".from");
    }
    if (!to_ok) {
      add_error(&out, "MISSING_NODE", "connection to unknown node '" + conn.to + "'.", path + ".to");
    }
    if (conn.from == "output" || conn.to == "input") {
      add_error(&out, "TERMINAL", "cannot connect from output or to input.", path);
    }
    if (from_side) {
      if (conn.kind != "sidechain" && conn.kind != "control") {
        add_error(&out, "SIDE_KIND", "sidechain '" + conn.from + "' must use kind sidechain or control.", path);
      }
      const DspNode* to_node = find_node(graph, conn.to);
      if (!to_node || !dsp_node_is_control(to_node->type)) {
        add_error(&out, "SIDE_TARGET", "sidechain '" + conn.from + "' must feed a control node.", path + ".to");
      }
    } else if (conn.kind == "sidechain") {
      add_error(&out, "SIDE_FROM", "sidechain connections must start from a sidechain id.", path + ".from");
    }
    if (is_audio_kind(conn.kind)) {
      audio_adj[conn.from].push_back(conn.to);
      audio_rev[conn.to].push_back(conn.from);
      if (conn.from == "input") {
        has_from_input = true;
      }
      if (conn.to == "output") {
        has_to_output = true;
      }
      const DspNode* from_node = find_node(graph, conn.from);
      const DspNode* to_node = find_node(graph, conn.to);
      if (from_node && dsp_node_is_control(from_node->type)) {
        add_error(&out, "CONTROL_AUDIO", "control node '" + conn.from + "' cannot feed an audio connection.",
                  path);
      }
      if (to_node && dsp_node_is_control(to_node->type)) {
        add_error(&out, "CONTROL_AUDIO", "control node '" + conn.to + "' cannot take an audio connection.", path);
      }
    }
  }
  if (!has_from_input || !has_to_output) {
    add_error(&out, "IO", "graph must connect input and output.", "connections");
  }

  std::set<std::string> from_input;
  dfs_reach(audio_adj, "input", &from_input);
  std::set<std::string> to_output;
  dfs_reach(audio_rev, "output", &to_output);
  if (!from_input.count("output")) {
    add_error(&out, "IO", "no audio path from input to output.", "connections");
  }
  for (const DspNode& node : graph.nodes) {
    if (dsp_node_is_control(node.type)) {
      continue;
    }
    if (!from_input.count(node.id) || !to_output.count(node.id)) {
      add_error(&out, "DISCONNECTED", "audio node '" + node.id + "' is not on an input-to-output path.",
                "nodes");
    }
  }

  std::vector<std::string> audio_nodes;
  for (const DspNode& node : graph.nodes) {
    if (!dsp_node_is_control(node.type)) {
      audio_nodes.push_back(node.id);
    }
  }
  const auto sccs = strongly_connected(audio_adj, audio_nodes);
  for (const auto& component : sccs) {
    if (!scc_has_cycle(component, audio_adj)) {
      continue;
    }
    bool delayed = false;
    for (const std::string& id : component) {
      const DspNode* node = find_node(graph, id);
      if (node && dsp_node_breaks_cycle(node->type)) {
        delayed = true;
        break;
      }
    }
    if (!delayed) {
      add_error(&out, "CYCLE", "audio cycle without an explicit delay or feedback node.", "connections");
    }
  }

  auto resolve_target = [&](const std::string& target, const std::string& path) -> bool {
    if (target == "wetDry") {
      return true;
    }
    const auto dot = target.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= target.size()) {
      add_error(&out, "TARGET", "target '" + target + "' must be node.param or wetDry.", path);
      return false;
    }
    const std::string node_id = target.substr(0, dot);
    const std::string param = target.substr(dot + 1);
    const DspNode* node = find_node(graph, node_id);
    if (!node) {
      add_error(&out, "TARGET", "target node '" + node_id + "' does not exist.", path);
      return false;
    }
    if (!dsp_node_has_param(node->type, param)) {
      add_error(&out, "TARGET", "parameter '" + param + "' does not exist on " + node_id + ".", path);
      return false;
    }
    return true;
  };

  std::set<std::string> control_used;
  for (std::size_t i = 0; i < graph.modulations.size(); ++i) {
    const DspModulation& mod = graph.modulations[i];
    const std::string path = "modulations[" + std::to_string(i) + "]";
    if (!std::isfinite(mod.depth) || mod.depth < -1.0 || mod.depth > 1.0) {
      add_error(&out, "MOD_DEPTH", "modulation depth must be between -1 and 1.", path + ".depth");
    }
    const DspNode* source_node = find_node(graph, mod.source);
    const bool source_side = side_ids.count(mod.source) != 0;
    if (source_node) {
      if (!dsp_node_is_control(source_node->type)) {
        add_error(&out, "MOD_SOURCE", "modulation source '" + mod.source + "' is not a control node.",
                  path + ".source");
      } else {
        control_used.insert(mod.source);
      }
    } else if (!source_side) {
      add_error(&out, "MOD_SOURCE", "modulation source '" + mod.source + "' does not exist.", path + ".source");
    }
    if (resolve_target(mod.target, path + ".target") && mod.target.find(".feedback") != std::string::npos) {
      const auto dot = mod.target.find('.');
      const DspNode* node = find_node(graph, mod.target.substr(0, dot));
      const double current = node ? node_param(*node, "feedback", 0.0) : 0.0;
      if (current + mod.depth > kDspMaxFeedback + 1e-9) {
        add_error(&out, "MOD_FEEDBACK", "modulation would push feedback above 0.95.", path);
      }
    }
  }

  for (const DspNode& node : graph.nodes) {
    if (dsp_node_is_control(node.type) && !control_used.count(node.id)) {
      add_error(&out, "DISCONNECTED", "control node '" + node.id + "' is not used as a modulation source.",
                "nodes");
    }
  }

  std::set<std::string> macro_names;
  for (std::size_t i = 0; i < graph.macros.size(); ++i) {
    const DspMacro& macro = graph.macros[i];
    const std::string path = "macros[" + std::to_string(i) + "]";
    if (macro.name.empty() || macro.name.size() > 32) {
      add_error(&out, "MACRO_NAME", "macro name must be 1-32 characters.", path + ".name");
    }
    if (!macro_names.insert(ascii_lower(macro.name)).second) {
      add_error(&out, "MACRO_NAME", "duplicate macro name '" + macro.name + "'.", path + ".name");
    }
    if (!std::isfinite(macro.min) || !std::isfinite(macro.max) || macro.max <= macro.min) {
      add_error(&out, "MACRO_RANGE", "macro min must be < max.", path);
    }
    if (!std::isfinite(macro.default_value) || macro.default_value < macro.min ||
        macro.default_value > macro.max) {
      add_error(&out, "MACRO_RANGE", "macro default is outside min/max.", path + ".default");
    }
    if (macro.mapping.empty()) {
      add_error(&out, "MACRO_MAP", "macro '" + macro.name + "' has no mapping.", path + ".mapping");
    }
    for (const std::string& target : macro.mapping) {
      resolve_target(target, path + ".mapping");
    }
  }

  out.ok = out.errors.empty();
  return out;
}

DspValidation validate_dsp_graph_json(const nlohmann::json& in) {
  DspGraph graph;
  std::string error;
  if (!parse_dsp_graph(in, &graph, &error)) {
    DspValidation out;
    add_error(&out, "PARSE", error.empty() ? "Could not parse DSP graph." : error, "");
    return out;
  }
  return validate_dsp_graph(graph);
}

nlohmann::json dsp_validation_json(const DspValidation& validation) {
  nlohmann::json errors = nlohmann::json::array();
  for (const DspIssue& issue : validation.errors) {
    errors.push_back({{"code", issue.code}, {"message", issue.message}, {"path", issue.path}});
  }
  nlohmann::json warnings = nlohmann::json::array();
  for (const DspIssue& issue : validation.warnings) {
    warnings.push_back({{"code", issue.code}, {"message", issue.message}, {"path", issue.path}});
  }
  nlohmann::json result = {
      {"ok", validation.ok},
      {"error", validation.error},
      {"graphId", validation.graph_id},
      {"name", validation.name},
      {"nodeCount", validation.node_count},
      {"connectionCount", validation.connection_count},
      {"cpuWeight", validation.cpu_weight},
      {"errors", std::move(errors)},
      {"warnings", std::move(warnings)},
      {"emittedJsfx", false},
  };
  return result;
}

}  // namespace rpos
