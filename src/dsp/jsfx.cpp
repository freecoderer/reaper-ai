#include "dsp/jsfx.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace rpos {
namespace {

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
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
      key.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
  }
  return key;
}

std::string eel_id(const std::string& id) {
  std::string out = "n_";
  out.reserve(id.size() + 2);
  for (unsigned char c : id) {
    if (std::isalnum(c) || c == '_') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('_');
    }
  }
  return out;
}

std::string fnv1a_hex(const std::string& text) {
  std::uint64_t hash = 14695981039346656037ull;
  for (unsigned char c : text) {
    hash ^= static_cast<std::uint64_t>(c);
    hash *= 1099511628211ull;
  }
  std::ostringstream out;
  out << std::hex << std::setfill('0') << std::setw(16) << hash;
  return out.str();
}

const DspNode* find_node(const DspGraph& graph, const std::string& id) {
  for (const DspNode& node : graph.nodes) {
    if (node.id == id) {
      return &node;
    }
  }
  return nullptr;
}

bool has_mix_macro(const DspGraph& graph) {
  for (const DspMacro& macro : graph.macros) {
    for (const std::string& target : macro.mapping) {
      if (alnum_lower(target) == "wetdry") {
        return true;
      }
    }
  }
  return false;
}

bool source_is_safe(const std::string& source) {
  const char* banned[] = {"file_open", "file_string", "file_var", "file_riff", "file_mem",
                          "execute(", "system(", "gfx_", "fopen", "url"};
  const std::string lower = ascii_lower(source);
  for (const char* token : banned) {
    if (lower.find(token) != std::string::npos) {
      return false;
    }
  }
  return true;
}

std::string lerp_eel(const std::string& t, double designed, double pmin, double pmax) {
  std::ostringstream out;
  out.setf(std::ios::fixed);
  out.precision(8);
  out << t << " <= 0.5 ? (" << pmin << " + (" << designed << " - " << pmin << ") * (" << t << " / 0.5)) : ("
      << designed << " + (" << pmax << " - " << designed << ") * ((" << t << " - 0.5) / 0.5))";
  return out.str();
}

void emit_node_init(std::ostringstream& init, const DspNode& node) {
  const std::string id = eel_id(node.id);
  const char* type = canonical_dsp_node_type(node.type);
  if (!type) {
    return;
  }
  const std::string kind = type;
  init << id << "_o0 = 0;\n" << id << "_o1 = 0;\n" << id << "_z0 = 0;\n" << id << "_z1 = 0;\n";
  if (kind == "delay") {
    init << id << "_cap = srate * 2;\n";
    init << id << "_cap > 384000 ? " << id << "_cap = 384000;\n";
    init << id << "_cap < 64 ? " << id << "_cap = 64;\n";
    init << id << "_base = heap;\n";
    init << "heap += " << id << "_cap * 2 + 8;\n";
    init << id << "_pos = 0;\n";
    init << "i = 0;\nloop(" << id << "_cap * 2, " << id << "_base[i] = 0; i += 1;);\n";
  } else if (kind == "pitch_modulation" || kind == "chorus") {
    init << id << "_cap = srate * 0.05;\n";
    init << id << "_cap > 9600 ? " << id << "_cap = 9600;\n";
    init << id << "_cap < 32 ? " << id << "_cap = 32;\n";
    init << id << "_base = heap;\n";
    init << "heap += " << id << "_cap * 2 + 8;\n";
    init << id << "_pos = 0;\n" << id << "_ph = 0;\n";
    init << "i = 0;\nloop(" << id << "_cap * 2, " << id << "_base[i] = 0; i += 1;);\n";
  } else if (kind == "lowpass" || kind == "highpass" || kind == "peaking") {
    init << id << "_lp0 = 0;\n" << id << "_lp1 = 0;\n";
    init << id << "_lpb0 = 0;\n" << id << "_lpb1 = 0;\n";
  } else if (kind == "lfo") {
    init << id << "_ph = 0;\n" << id << "_o = 0;\n";
  } else if (kind == "envelope_follower") {
    init << id << "_env = 0;\n" << id << "_o = 0;\n";
  } else if (kind == "compressor" || kind == "gate") {
    init << id << "_env = 0;\n";
  }
}

void emit_mix_inputs(std::ostringstream& sample, const DspGraph& graph, const DspNode& node,
                     const std::vector<std::string>& processed) {
  const std::string id = eel_id(node.id);
  sample << id << "_i0 = 0;\n" << id << "_i1 = 0;\n";
  bool any = false;
  const bool control = dsp_node_is_control(node.type);
  for (const DspConnection& conn : graph.connections) {
    if (conn.to != node.id) {
      continue;
    }
    const bool audio = conn.kind.empty() || conn.kind == "audio";
    const bool side = conn.kind == "sidechain" || conn.kind == "control";
    if (control) {
      if (!audio && !side) {
        continue;
      }
    } else if (!audio) {
      continue;
    }
    any = true;
    if (dsp_sidechain_index(graph, conn.from) >= 0) {
      const std::string src = eel_id(conn.from);
      sample << id << "_i0 += " << src << "_0;\n" << id << "_i1 += " << src << "_1;\n";
      continue;
    }
    if (conn.from == "input") {
      sample << id << "_i0 += dry0;\n" << id << "_i1 += dry1;\n";
      continue;
    }
    const bool ready = std::find(processed.begin(), processed.end(), conn.from) != processed.end();
    const std::string src = eel_id(conn.from);
    if (ready) {
      sample << id << "_i0 += " << src << "_o0;\n" << id << "_i1 += " << src << "_o1;\n";
    } else {
      sample << id << "_i0 += " << src << "_z0;\n" << id << "_i1 += " << src << "_z1;\n";
    }
  }
  if (!any && control) {
    sample << id << "_i0 += dry0;\n" << id << "_i1 += dry1;\n";
  }
}

void emit_node_sample(std::ostringstream& sample, const DspNode& node) {
  const std::string id = eel_id(node.id);
  const char* type = canonical_dsp_node_type(node.type);
  if (!type) {
    return;
  }
  const std::string kind = type;
  if (kind == "gain") {
    sample << id << "_g = 10^(" << id << "_gainDb / 20);\n";
    sample << id << "_o0 = " << id << "_i0 * " << id << "_g;\n";
    sample << id << "_o1 = " << id << "_i1 * " << id << "_g;\n";
  } else if (kind == "pan") {
    sample << id << "_ang = (" << id << "_pan + 1) * 0.25 * $pi;\n";
    sample << id << "_o0 = " << id << "_i0 * cos(" << id << "_ang);\n";
    sample << id << "_o1 = " << id << "_i1 * sin(" << id << "_ang);\n";
  } else if (kind == "delay") {
    sample << id << "_ts = " << id << "_timeMs * srate * 0.001;\n";
    sample << id << "_ts < 1 ? " << id << "_ts = 1;\n";
    sample << id << "_ts > " << id << "_cap - 1 ? " << id << "_ts = " << id << "_cap - 1;\n";
    sample << id << "_rp = " << id << "_pos - " << id << "_ts;\n";
    sample << id << "_rp < 0 ? " << id << "_rp += " << id << "_cap;\n";
    sample << id << "_d0 = " << id << "_base[" << id << "_rp * 2];\n";
    sample << id << "_d1 = " << id << "_base[" << id << "_rp * 2 + 1];\n";
    sample << id << "_fb = " << id << "_feedback;\n";
    sample << id << "_fb > 0.95 ? " << id << "_fb = 0.95;\n";
    sample << id << "_fb < 0 ? " << id << "_fb = 0;\n";
    sample << id << "_base[" << id << "_pos * 2] = " << id << "_i0 + " << id << "_d0 * " << id << "_fb;\n";
    sample << id << "_base[" << id << "_pos * 2 + 1] = " << id << "_i1 + " << id << "_d1 * " << id
           << "_fb;\n";
    sample << id << "_pos += 1;\n";
    sample << id << "_pos >= " << id << "_cap ? " << id << "_pos = 0;\n";
    sample << id << "_o0 = " << id << "_d0;\n" << id << "_o1 = " << id << "_d1;\n";
  } else if (kind == "feedback") {
    sample << id << "_o0 = " << id << "_i0 * " << id << "_gain;\n";
    sample << id << "_o1 = " << id << "_i1 * " << id << "_gain;\n";
  } else if (kind == "lowpass") {
    sample << id << "_cut = " << id << "_cutoffHz;\n";
    sample << id << "_cut < 20 ? " << id << "_cut = 20;\n";
    sample << id << "_cut > srate * 0.45 ? " << id << "_cut = srate * 0.45;\n";
    sample << id << "_c = 1 - exp(-2 * $pi * " << id << "_cut / srate);\n";
    sample << id << "_lp0 += " << id << "_c * (" << id << "_i0 - " << id << "_lp0);\n";
    sample << id << "_lp1 += " << id << "_c * (" << id << "_i1 - " << id << "_lp1);\n";
    sample << id << "_o0 = " << id << "_lp0;\n" << id << "_o1 = " << id << "_lp1;\n";
  } else if (kind == "highpass") {
    sample << id << "_cut = " << id << "_cutoffHz;\n";
    sample << id << "_cut < 20 ? " << id << "_cut = 20;\n";
    sample << id << "_cut > srate * 0.45 ? " << id << "_cut = srate * 0.45;\n";
    sample << id << "_c = 1 - exp(-2 * $pi * " << id << "_cut / srate);\n";
    sample << id << "_lp0 += " << id << "_c * (" << id << "_i0 - " << id << "_lp0);\n";
    sample << id << "_lp1 += " << id << "_c * (" << id << "_i1 - " << id << "_lp1);\n";
    sample << id << "_o0 = " << id << "_i0 - " << id << "_lp0;\n";
    sample << id << "_o1 = " << id << "_i1 - " << id << "_lp1;\n";
  } else if (kind == "peaking") {
    sample << id << "_cut = " << id << "_freqHz;\n";
    sample << id << "_cut < 20 ? " << id << "_cut = 20;\n";
    sample << id << "_g = 10^(" << id << "_gainDb / 20) - 1;\n";
    sample << id << "_c = 1 - exp(-2 * $pi * " << id << "_cut / srate);\n";
    sample << id << "_cb = 1 - exp(-2 * $pi * " << id << "_cut * 0.5 / srate);\n";
    sample << id << "_lp0 += " << id << "_c * (" << id << "_i0 - " << id << "_lp0);\n";
    sample << id << "_lp1 += " << id << "_c * (" << id << "_i1 - " << id << "_lp1);\n";
    sample << id << "_lpb0 += " << id << "_cb * (" << id << "_i0 - " << id << "_lpb0);\n";
    sample << id << "_lpb1 += " << id << "_cb * (" << id << "_i1 - " << id << "_lpb1);\n";
    sample << id << "_o0 = " << id << "_i0 + (" << id << "_lpb0 - " << id << "_lp0) * " << id << "_g;\n";
    sample << id << "_o1 = " << id << "_i1 + (" << id << "_lpb1 - " << id << "_lp1) * " << id << "_g;\n";
  } else if (kind == "saturation" || kind == "waveshape") {
    sample << id << "_a = 1 + " << id << "_amount * 4;\n";
    sample << id << "_o0 = " << id << "_i0 * " << id << "_a / (1 + abs(" << id << "_i0 * " << id << "_a));\n";
    sample << id << "_o1 = " << id << "_i1 * " << id << "_a / (1 + abs(" << id << "_i1 * " << id << "_a));\n";
  } else if (kind == "clip") {
    sample << id << "_thr = 10^(" << id << "_thresholdDb / 20);\n";
    sample << id << "_o0 = min(max(" << id << "_i0, -" << id << "_thr), " << id << "_thr);\n";
    sample << id << "_o1 = min(max(" << id << "_i1, -" << id << "_thr), " << id << "_thr);\n";
  } else if (kind == "compressor") {
    sample << id << "_thr = 10^(" << id << "_thresholdDb / 20);\n";
    sample << id << "_lvl = max(abs(" << id << "_i0), abs(" << id << "_i1));\n";
    sample << id << "_at = 1 - exp(-1 / max(" << id << "_attackMs * srate * 0.001, 1));\n";
    sample << id << "_rt = 1 - exp(-1 / max(" << id << "_releaseMs * srate * 0.001, 1));\n";
    sample << id << "_lvl > " << id << "_env ? " << id << "_env += (" << id << "_lvl - " << id << "_env) * "
           << id << "_at : " << id << "_env += (" << id << "_lvl - " << id << "_env) * " << id << "_rt;\n";
    sample << id << "_gr = 1;\n";
    sample << id << "_env > " << id << "_thr ? " << id << "_gr = (" << id << "_thr + (" << id
           << "_env - " << id << "_thr) / max(" << id << "_ratio, 1)) / max(" << id << "_env, 0.000001);\n";
    sample << id << "_o0 = " << id << "_i0 * " << id << "_gr;\n";
    sample << id << "_o1 = " << id << "_i1 * " << id << "_gr;\n";
  } else if (kind == "limiter") {
    sample << id << "_thr = 10^(" << id << "_ceilingDb / 20);\n";
    sample << id << "_o0 = min(max(" << id << "_i0, -" << id << "_thr), " << id << "_thr);\n";
    sample << id << "_o1 = min(max(" << id << "_i1, -" << id << "_thr), " << id << "_thr);\n";
  } else if (kind == "gate") {
    sample << id << "_thr = 10^(" << id << "_thresholdDb / 20);\n";
    sample << id << "_lvl = max(abs(" << id << "_i0), abs(" << id << "_i1));\n";
    sample << id << "_env = " << id << "_lvl > " << id << "_env ? " << id << "_lvl : " << id
           << "_env * 0.999;\n";
    sample << id << "_g = " << id << "_env > " << id << "_thr ? 1 : 0;\n";
    sample << id << "_o0 = " << id << "_i0 * " << id << "_g;\n";
    sample << id << "_o1 = " << id << "_i1 * " << id << "_g;\n";
  } else if (kind == "lfo") {
    sample << id << "_ph += " << id << "_rateHz * 2 * $pi / srate;\n";
    sample << id << "_ph >= 2 * $pi ? " << id << "_ph -= 2 * $pi;\n";
    sample << id << "_o = sin(" << id << "_ph) * " << id << "_depth;\n";
    sample << id << "_bipolar < 0.5 ? " << id << "_o = 0.5 + 0.5 * " << id << "_o;\n";
  } else if (kind == "envelope_follower") {
    sample << id << "_lvl = max(abs(" << id << "_i0), abs(" << id << "_i1));\n";
    sample << id << "_at = 1 - exp(-1 / max(" << id << "_attackMs * srate * 0.001, 1));\n";
    sample << id << "_rt = 1 - exp(-1 / max(" << id << "_releaseMs * srate * 0.001, 1));\n";
    sample << id << "_lvl > " << id << "_env ? " << id << "_env += (" << id << "_lvl - " << id << "_env) * "
           << id << "_at : " << id << "_env += (" << id << "_lvl - " << id << "_env) * " << id << "_rt;\n";
    sample << id << "_o = min(max(" << id << "_env, 0), 1);\n";
  } else if (kind == "pitch_modulation") {
    sample << id << "_ph += " << id << "_rateHz * 2 * $pi / srate;\n";
    sample << id << "_ph >= 2 * $pi ? " << id << "_ph -= 2 * $pi;\n";
    sample << id << "_base_ms = 8;\n";
    sample << id << "_dep = (2^(" << id << "_depthCents / 1200) - 1) * " << id << "_base_ms * srate * 0.001;\n";
    sample << id << "_ts = " << id << "_base_ms * srate * 0.001 + sin(" << id << "_ph) * " << id << "_dep;\n";
    sample << id << "_ts < 1 ? " << id << "_ts = 1;\n";
    sample << id << "_ts > " << id << "_cap - 1 ? " << id << "_ts = " << id << "_cap - 1;\n";
    sample << id << "_rp = " << id << "_pos - " << id << "_ts;\n";
    sample << id << "_rp < 0 ? " << id << "_rp += " << id << "_cap;\n";
    sample << id << "_o0 = " << id << "_base[" << id << "_rp * 2];\n";
    sample << id << "_o1 = " << id << "_base[" << id << "_rp * 2 + 1];\n";
    sample << id << "_base[" << id << "_pos * 2] = " << id << "_i0;\n";
    sample << id << "_base[" << id << "_pos * 2 + 1] = " << id << "_i1;\n";
    sample << id << "_pos += 1;\n";
    sample << id << "_pos >= " << id << "_cap ? " << id << "_pos = 0;\n";
  } else if (kind == "chorus") {
    sample << id << "_ph += " << id << "_rateHz * 2 * $pi / srate;\n";
    sample << id << "_ph >= 2 * $pi ? " << id << "_ph -= 2 * $pi;\n";
    sample << id << "_ts = 12 * srate * 0.001 + sin(" << id << "_ph) * " << id << "_depthMs * srate * 0.001;\n";
    sample << id << "_ts < 1 ? " << id << "_ts = 1;\n";
    sample << id << "_ts > " << id << "_cap - 1 ? " << id << "_ts = " << id << "_cap - 1;\n";
    sample << id << "_rp = " << id << "_pos - " << id << "_ts;\n";
    sample << id << "_rp < 0 ? " << id << "_rp += " << id << "_cap;\n";
    sample << id << "_d0 = " << id << "_base[" << id << "_rp * 2];\n";
    sample << id << "_d1 = " << id << "_base[" << id << "_rp * 2 + 1];\n";
    sample << id << "_base[" << id << "_pos * 2] = " << id << "_i0;\n";
    sample << id << "_base[" << id << "_pos * 2 + 1] = " << id << "_i1;\n";
    sample << id << "_pos += 1;\n";
    sample << id << "_pos >= " << id << "_cap ? " << id << "_pos = 0;\n";
    sample << id << "_mx = " << id << "_mix;\n";
    sample << id << "_o0 = " << id << "_i0 * (1 - " << id << "_mx) + " << id << "_d0 * " << id << "_mx;\n";
    sample << id << "_o1 = " << id << "_i1 * (1 - " << id << "_mx) + " << id << "_d1 * " << id << "_mx;\n";
  } else {
    sample << id << "_o0 = " << id << "_i0;\n" << id << "_o1 = " << id << "_i1;\n";
  }
}

void emit_default_params(std::ostringstream& slider, const DspGraph& graph) {
  slider.setf(std::ios::fixed);
  slider.precision(8);
  for (const DspNode& node : graph.nodes) {
    const char* type = canonical_dsp_node_type(node.type);
    if (!type) {
      continue;
    }
    const std::string id = eel_id(node.id);
    const std::string kind = type;
    auto setp = [&](const char* name, double fallback) {
      slider << id << "_" << name << " = " << dsp_node_param_value(node, name, fallback) << ";\n";
    };
    if (kind == "gain") {
      setp("gainDb", 0);
    } else if (kind == "pan") {
      setp("pan", 0);
    } else if (kind == "delay") {
      setp("timeMs", 250);
      setp("feedback", 0);
    } else if (kind == "feedback") {
      setp("gain", 0.2);
    } else if (kind == "lowpass" || kind == "highpass") {
      setp("cutoffHz", 4000);
      setp("q", 0.707);
    } else if (kind == "peaking") {
      setp("freqHz", 1000);
      setp("gainDb", 0);
      setp("q", 0.707);
    } else if (kind == "saturation" || kind == "waveshape") {
      setp("amount", 0.25);
    } else if (kind == "clip") {
      setp("thresholdDb", -1);
    } else if (kind == "compressor") {
      setp("thresholdDb", -18);
      setp("ratio", 4);
      setp("attackMs", 10);
      setp("releaseMs", 80);
    } else if (kind == "limiter") {
      setp("ceilingDb", -1);
    } else if (kind == "gate") {
      setp("thresholdDb", -40);
    } else if (kind == "lfo") {
      setp("rateHz", 1);
      setp("depth", 0.5);
      setp("bipolar", 1);
    } else if (kind == "envelope_follower") {
      setp("attackMs", 10);
      setp("releaseMs", 80);
    } else if (kind == "pitch_modulation") {
      setp("depthCents", 10);
      setp("rateHz", 0.7);
    } else if (kind == "chorus") {
      setp("rateHz", 0.8);
      setp("depthMs", 3);
      setp("mix", 0.5);
    }
  }
}

void emit_macro_mapping(std::ostringstream& slider_code, const DspGraph& graph, const JsfxSlider& slot) {
  const std::string t = "slider" + std::to_string(slot.index);
  for (const std::string& target : slot.mapping) {
    if (alnum_lower(target) == "wetdry") {
      slider_code << "wet = " << t << ";\n";
      continue;
    }
    const auto dot = target.find('.');
    if (dot == std::string::npos) {
      continue;
    }
    const std::string node_id = target.substr(0, dot);
    const std::string param = target.substr(dot + 1);
    const DspNode* node = find_node(graph, node_id);
    if (!node) {
      continue;
    }
    const char* type = canonical_dsp_node_type(node->type);
    if (!type) {
      continue;
    }
    double pmin = 0;
    double pmax = 1;
    if (!dsp_param_range(type, param, &pmin, &pmax)) {
      continue;
    }
    const double designed = dsp_node_param_value(*node, param.c_str(), (pmin + pmax) * 0.5);
    slider_code << eel_id(node_id) << "_" << param << " = " << lerp_eel(t, designed, pmin, pmax) << ";\n";
  }
}

void emit_modulations(std::ostringstream& sample, const DspGraph& graph) {
  for (const DspModulation& mod : graph.modulations) {
    const DspNode* src = find_node(graph, mod.source);
    if (!src || !dsp_node_is_control(src->type)) {
      continue;
    }
    const auto dot = mod.target.find('.');
    if (dot == std::string::npos) {
      continue;
    }
    const std::string node_id = mod.target.substr(0, dot);
    const std::string param = mod.target.substr(dot + 1);
    const DspNode* dest = find_node(graph, node_id);
    if (!dest) {
      continue;
    }
    const char* type = canonical_dsp_node_type(dest->type);
    if (!type) {
      continue;
    }
    double pmin = 0;
    double pmax = 1;
    if (!dsp_param_range(type, param, &pmin, &pmax)) {
      continue;
    }
    const std::string var = eel_id(node_id) + "_" + param;
    const std::string ctl = eel_id(src->id) + "_o";
    sample.setf(std::ios::fixed);
    sample.precision(8);
    sample << var << " += " << ctl << " * " << mod.depth << " * (" << pmax << " - " << pmin << ");\n";
    sample << var << " < " << pmin << " ? " << var << " = " << pmin << ";\n";
    sample << var << " > " << pmax << " ? " << var << " = " << pmax << ";\n";
  }
}

}  // namespace

bool dsp_intent_is_reactive(const std::string& key) {
  return key == "darkenonkick" || key == "kickdarken" || key == "darkenguitaronkick" ||
         key == "kicktransientdarken";
}

bool dsp_intent_has_preset(const std::string& intent) {
  const std::string key = alnum_lower(intent);
  return key == "darktapedelay" || key == "meltingecho" || key == "tapedelay" ||
         key == "darkunstabletapedelay" || dsp_intent_is_reactive(key);
}

nlohmann::json kick_darken_graph_json() {
  nlohmann::json graph = nlohmann::json::object();
  graph["type"] = "effect_graph";
  graph["id"] = "graph_kick_darken";
  graph["name"] = "Kick Darken";
  graph["version"] = 1;
  graph["wetDry"] = 1.0;
  nlohmann::json env = nlohmann::json::object();
  env["id"] = "env_1";
  env["type"] = "envelope_follower";
  env["parameters"] = {{"attackMs", 8}, {"releaseMs", 180}};
  nlohmann::json filter = nlohmann::json::object();
  filter["id"] = "filter_1";
  filter["type"] = "lowpass";
  filter["parameters"] = {{"cutoffHz", 12000}};
  graph["nodes"] = nlohmann::json::array({env, filter});
  nlohmann::json side_conn = nlohmann::json::object();
  side_conn["from"] = "side_kick";
  side_conn["to"] = "env_1";
  side_conn["kind"] = "sidechain";
  graph["connections"] = nlohmann::json::array({
      nlohmann::json::array({"input", "filter_1"}),
      nlohmann::json::array({"filter_1", "output"}),
      side_conn,
  });
  nlohmann::json mod = nlohmann::json::object();
  mod["source"] = "env_1";
  mod["target"] = "filter_1.cutoffHz";
  mod["depth"] = -0.75;
  graph["modulations"] = nlohmann::json::array({mod});
  nlohmann::json darkness = nlohmann::json::object();
  darkness["name"] = "Darkness";
  darkness["mapping"] = nlohmann::json::array({"filter_1.cutoffHz"});
  nlohmann::json mix = nlohmann::json::object();
  mix["name"] = "Mix";
  mix["mapping"] = nlohmann::json::array({"wetDry"});
  graph["macros"] = nlohmann::json::array({darkness, mix});
  nlohmann::json side = nlohmann::json::object();
  side["id"] = "side_kick";
  side["role"] = "kick_transient";
  graph["sidechains"] = nlohmann::json::array({side});
  return graph;
}

nlohmann::json melting_echo_graph_json() {
  nlohmann::json graph = nlohmann::json::object();
  graph["type"] = "effect_graph";
  graph["id"] = "graph_melting_echo";
  graph["name"] = "Melting Echo";
  graph["version"] = 1;
  graph["wetDry"] = 1.0;
  graph["nodes"] = nlohmann::json::array({
      {{"id", "delay_1"}, {"type", "delay"}, {"parameters", {{"timeMs", 320}, {"feedback", 0.45}}}},
      {{"id", "pitch_mod_1"},
       {"type", "pitch_modulation"},
       {"parameters", {{"depthCents", 15}, {"rateHz", 0.7}}}},
      {{"id", "filter_1"}, {"type", "lowpass"}, {"parameters", {{"cutoffHz", 4200}}}},
      {{"id", "saturation_1"}, {"type", "saturation"}, {"parameters", {{"amount", 0.25}}}},
  });
  graph["connections"] = nlohmann::json::array({
      nlohmann::json::array({"input", "delay_1"}),
      nlohmann::json::array({"delay_1", "pitch_mod_1"}),
      nlohmann::json::array({"pitch_mod_1", "filter_1"}),
      nlohmann::json::array({"filter_1", "saturation_1"}),
      nlohmann::json::array({"saturation_1", "output"}),
  });
  graph["macros"] = nlohmann::json::array({
      {{"name", "Melt"}, {"mapping", nlohmann::json::array({"delay_1.feedback", "pitch_mod_1.depthCents"})}},
      {{"name", "Instability"},
       {"mapping", nlohmann::json::array({"pitch_mod_1.depthCents", "pitch_mod_1.rateHz"})}},
      {{"name", "Darkness"}, {"mapping", nlohmann::json::array({"filter_1.cutoffHz"})}},
      {{"name", "Feedback"}, {"mapping", nlohmann::json::array({"delay_1.feedback"})}},
      {{"name", "Mix"}, {"mapping", nlohmann::json::array({"wetDry"})}},
  });
  return graph;
}

nlohmann::json preset_dsp_graph_json(const std::string& intent) {
  if (!dsp_intent_has_preset(intent)) {
    return nlohmann::json::object();
  }
  if (dsp_intent_is_reactive(alnum_lower(intent))) {
    return kick_darken_graph_json();
  }
  return melting_echo_graph_json();
}

JsfxCompile compile_dsp_graph_to_jsfx(const DspGraph& graph) {
  JsfxCompile out;
  out.validation = validate_dsp_graph(graph);
  if (!out.validation.ok) {
    out.error = out.validation.error.empty() ? "DSP graph is invalid." : out.validation.error;
    return out;
  }

  out.slug = dsp_graph_slug(graph);
  out.desc = graph.name.empty() ? "Generated Effect" : graph.name;
  out.relative_path = "reaper_production_os/generated/" + out.slug;
  out.sidechain_count = static_cast<int>(graph.sidechains.size());

  int slider_index = 1;
  for (const DspMacro& macro : graph.macros) {
    JsfxSlider slot;
    slot.index = slider_index++;
    slot.name = macro.name;
    slot.min = macro.min;
    slot.max = macro.max;
    slot.default_value = macro.default_value;
    slot.mapping = macro.mapping;
    out.sliders.push_back(std::move(slot));
  }
  if (!has_mix_macro(graph)) {
    JsfxSlider mix;
    mix.index = slider_index++;
    mix.name = "Mix";
    mix.min = 0;
    mix.max = 1;
    mix.default_value = graph.wet_dry;
    mix.mapping = {"wetDry"};
    out.sliders.push_back(std::move(mix));
  }

  std::ostringstream header;
  header.setf(std::ios::fixed);
  header.precision(6);
  header << "desc:" << out.desc << "\n";
  header << "author:reaper_production_os\n";
  header << "tags:generated" << (graph.sidechains.empty() ? " delay" : " reactive") << "\n";
  for (const JsfxSlider& slot : out.sliders) {
    header << "slider" << slot.index << ":" << slot.default_value << "<" << slot.min << "," << slot.max
           << ",0.001>" << slot.name << "\n";
  }
  header << "in_pin:left input\n";
  header << "in_pin:right input\n";
  for (std::size_t i = 0; i < graph.sidechains.size(); ++i) {
    header << "in_pin:sidechain " << (i + 1) << " left\n";
    header << "in_pin:sidechain " << (i + 1) << " right\n";
  }
  header << "out_pin:left output\n";
  header << "out_pin:right output\n";

  std::ostringstream init;
  init.setf(std::ios::fixed);
  init.precision(8);
  init << "@init\n";
  init << "srate < 1 ? srate = 44100;\n";
  init << "heap = 0;\n";
  init << "wet = " << graph.wet_dry << ";\n";
  init << "denorm = 10^(-20);\n";
  for (const DspNode& node : graph.nodes) {
    emit_node_init(init, node);
  }

  std::ostringstream slider;
  slider << "@slider\n";
  emit_default_params(slider, graph);
  slider << "wet = " << graph.wet_dry << ";\n";
  for (const JsfxSlider& slot : out.sliders) {
    emit_macro_mapping(slider, graph, slot);
  }

  std::ostringstream sample;
  sample << "@sample\n";
  sample << "dry0 = spl0;\n";
  sample << "dry1 = spl1;\n";
  for (std::size_t i = 0; i < graph.sidechains.size(); ++i) {
    const std::string sid = eel_id(graph.sidechains[i].id);
    const int spl = static_cast<int>(2 + i * 2);
    sample << sid << "_0 = spl" << spl << ";\n";
    sample << sid << "_1 = spl" << (spl + 1) << ";\n";
  }
  sample << "abs(spl0) < denorm ? spl0 = 0;\n";
  sample << "abs(spl1) < denorm ? spl1 = 0;\n";

  std::vector<std::string> processed;
  for (const DspNode& node : graph.nodes) {
    if (!dsp_node_is_control(node.type)) {
      continue;
    }
    emit_mix_inputs(sample, graph, node, processed);
    emit_node_sample(sample, node);
    processed.push_back(node.id);
  }
  emit_modulations(sample, graph);
  for (const DspNode& node : graph.nodes) {
    if (dsp_node_is_control(node.type)) {
      continue;
    }
    emit_mix_inputs(sample, graph, node, processed);
    emit_node_sample(sample, node);
    processed.push_back(node.id);
  }

  sample << "wet0 = 0;\nwet1 = 0;\n";
  bool any_out = false;
  for (const DspConnection& conn : graph.connections) {
    if (conn.to != "output") {
      continue;
    }
    if (!conn.kind.empty() && conn.kind != "audio") {
      continue;
    }
    any_out = true;
    if (conn.from == "input") {
      sample << "wet0 += dry0;\nwet1 += dry1;\n";
    } else {
      sample << "wet0 += " << eel_id(conn.from) << "_o0;\n";
      sample << "wet1 += " << eel_id(conn.from) << "_o1;\n";
    }
  }
  if (!any_out && !graph.nodes.empty()) {
    const DspNode& last = graph.nodes.back();
    sample << "wet0 += " << eel_id(last.id) << "_o0;\n";
    sample << "wet1 += " << eel_id(last.id) << "_o1;\n";
  }
  sample << "spl0 = dry0 * (1 - wet) + wet0 * wet;\n";
  sample << "spl1 = dry1 * (1 - wet) + wet1 * wet;\n";
  sample << "spl0 = min(max(spl0, -0.98), 0.98);\n";
  sample << "spl1 = min(max(spl1, -0.98), 0.98);\n";
  for (const DspNode& node : graph.nodes) {
    const std::string id = eel_id(node.id);
    sample << id << "_z0 = " << id << "_o0;\n";
    sample << id << "_z1 = " << id << "_o1;\n";
  }

  out.source = header.str() + "\n" + init.str() + "\n" + slider.str() + "\n" + sample.str();
  if (!source_is_safe(out.source)) {
    out.ok = false;
    out.error = "generated JSFX failed sandbox checks.";
    out.source.clear();
    return out;
  }
  out.hash = fnv1a_hex(out.source);
  out.ok = true;
  return out;
}

JsfxCompile compile_dsp_graph_json_to_jsfx(const nlohmann::json& in) {
  DspGraph graph;
  std::string error;
  if (!parse_dsp_graph(in, &graph, &error)) {
    JsfxCompile out;
    out.error = error.empty() ? "Could not parse DSP graph." : error;
    out.validation.error = out.error;
    return out;
  }
  return compile_dsp_graph_to_jsfx(graph);
}

}  // namespace rpos
