#include "plugins/capabilities.h"

#include "music/pitch.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace rpos {
namespace {

struct StockCapability {
  const char* needle;
  const char* const* tags;
  int tag_count;
};

const char* kEq[] = {"eq", "filtering", "tone_shaping", "masking_reduction"};
const char* kComp[] = {"dynamics", "compression"};
const char* kLimit[] = {"dynamics", "limiting"};
const char* kGate[] = {"dynamics", "gating"};
const char* kReverb[] = {"reverb", "space", "ambience"};
const char* kDelay[] = {"delay", "echo", "rhythmic_space"};
const char* kPitch[] = {"pitch"};
const char* kSynth[] = {"instrument", "synth"};
const char* kSampler[] = {"instrument", "sampler"};
const char* kFilter[] = {"eq", "filtering"};

const StockCapability kStock[] = {
    {"reaeq", kEq, 4},
    {"reafir", kFilter, 2},
    {"reacomp", kComp, 2},
    {"reaxcomp", kComp, 2},
    {"realimit", kLimit, 2},
    {"reagate", kGate, 2},
    {"reaverbate", kReverb, 3},
    {"reaverb", kReverb, 3},
    {"readelay", kDelay, 3},
    {"reapitch", kPitch, 1},
    {"reatune", kPitch, 1},
    {"reasynth", kSynth, 2},
    {"reasamplomatic", kSampler, 2},
};

std::string strip_type_prefix(const std::string& name) {
  const std::string lowered = ascii_lower(name);
  static const char* prefixes[] = {
      "vst3i: ", "vst3: ", "vsti: ", "vst2: ", "vst: ", "clap: ", "clapi: ", "aui: ", "au: ",
      "lv2: ",   "dx: ",   "js: ",   "builtin: "};
  for (const char* prefix : prefixes) {
    const std::size_t n = std::char_traits<char>::length(prefix);
    if (lowered.size() >= n && lowered.compare(0, n, prefix) == 0) {
      return trim_copy(name.substr(n));
    }
  }
  const auto colon = name.find(':');
  if (colon != std::string::npos && colon + 1 < name.size() && name[colon + 1] == ' ') {
    return trim_copy(name.substr(colon + 2));
  }
  return trim_copy(name);
}

std::string type_from_prefix(const std::string& label) {
  const std::string lowered = ascii_lower(trim_copy(label));
  if (lowered.rfind("vst3", 0) == 0) {
    return "vst3";
  }
  if (lowered.rfind("vst", 0) == 0) {
    return "vst";
  }
  if (lowered.rfind("clap", 0) == 0) {
    return "clap";
  }
  if (lowered.rfind("au", 0) == 0) {
    return "au";
  }
  if (lowered.rfind("lv2", 0) == 0) {
    return "lv2";
  }
  if (lowered.rfind("dx", 0) == 0) {
    return "dx";
  }
  if (lowered.rfind("js", 0) == 0) {
    return "js";
  }
  if (lowered == "video processor" || lowered.rfind("video", 0) == 0) {
    return "video";
  }
  if (lowered == "container") {
    return "container";
  }
  if (lowered.rfind("builtin", 0) == 0) {
    return "builtin";
  }
  return {};
}

bool contains_token(const std::string& haystack, const char* needle) {
  return haystack.find(needle) != std::string::npos;
}

void add_unique(std::vector<std::string>& tags, const char* tag) {
  const std::string value(tag);
  if (std::find(tags.begin(), tags.end(), value) == tags.end()) {
    tags.push_back(value);
  }
}

}  // namespace

std::string make_plugin_id(const std::string& ident_or_name) {
  const std::string& key = ident_or_name.empty() ? std::string("unknown") : ident_or_name;
  std::uint64_t hash = 14695981039346656037ull;
  for (unsigned char ch : key) {
    hash ^= static_cast<std::uint64_t>(ch);
    hash *= 1099511628211ull;
  }
  const char* digits = "0123456789abcdef";
  std::string out = "plugin_";
  out.resize(7 + 16);
  for (int i = 15; i >= 0; --i) {
    out[static_cast<std::size_t>(7 + i)] = digits[hash & 0xf];
    hash >>= 4;
  }
  return out;
}

std::string plugin_type_from_label(const std::string& name, const std::string& ident) {
  std::string type = type_from_prefix(name);
  if (type.empty()) {
    type = type_from_prefix(ident);
  }
  if (type.empty()) {
    type = "unknown";
  }
  return type;
}

std::string plugin_vendor_from_name(const std::string& name) {
  const std::string rest = strip_type_prefix(name);
  if (rest.size() < 4 || rest.back() != ')') {
    return {};
  }
  const auto open = rest.rfind(" (");
  if (open == std::string::npos || open + 2 >= rest.size()) {
    return {};
  }
  return rest.substr(open + 2, rest.size() - open - 3);
}

std::string plugin_short_name(const std::string& name) {
  std::string rest = strip_type_prefix(name);
  if (rest.size() >= 4 && rest.back() == ')') {
    const auto open = rest.rfind(" (");
    if (open != std::string::npos) {
      rest = rest.substr(0, open);
    }
  }
  return trim_copy(rest);
}

std::vector<std::string> plugin_capabilities_for(const std::string& name, const std::string& ident) {
  const std::string short_name = ascii_lower(plugin_short_name(name));
  const std::string ident_l = ascii_lower(ident);
  const std::string blob = short_name + " " + ascii_lower(name) + " " + ident_l;

  for (const StockCapability& stock : kStock) {
    if (contains_token(short_name, stock.needle) || contains_token(ident_l, stock.needle)) {
      std::vector<std::string> tags;
      tags.reserve(static_cast<std::size_t>(stock.tag_count));
      for (int i = 0; i < stock.tag_count; ++i) {
        tags.emplace_back(stock.tags[i]);
      }
      return tags;
    }
  }

  std::vector<std::string> tags;
  if (contains_token(blob, "equalizer") || contains_token(blob, " eq") || short_name == "eq" ||
      contains_token(short_name, "reaeq")) {
    add_unique(tags, "eq");
    add_unique(tags, "filtering");
  }
  if (contains_token(blob, "compress")) {
    add_unique(tags, "dynamics");
    add_unique(tags, "compression");
  }
  if (contains_token(blob, "reverb") || contains_token(blob, "verbate")) {
    add_unique(tags, "reverb");
    add_unique(tags, "space");
    add_unique(tags, "ambience");
  }
  if (contains_token(blob, "delay") || contains_token(blob, "echo")) {
    add_unique(tags, "delay");
    add_unique(tags, "echo");
  }
  if (contains_token(blob, "chorus")) {
    add_unique(tags, "chorus");
  }
  if (contains_token(blob, "distor") || contains_token(blob, "saturat") || contains_token(blob, "overdrive") ||
      contains_token(blob, "fuzz") || contains_token(blob, "crunch") || contains_token(blob, "waveshape") ||
      contains_token(blob, "amplifier") || contains_token(blob, "amp-model") || contains_token(blob, "amp model")) {
    add_unique(tags, "distortion");
  }
  if (contains_token(blob, "limit")) {
    add_unique(tags, "dynamics");
    add_unique(tags, "limiting");
  }
  if (contains_token(blob, "gate")) {
    add_unique(tags, "dynamics");
    add_unique(tags, "gating");
  }
  if (contains_token(blob, "pitch") || contains_token(blob, "tune")) {
    add_unique(tags, "pitch");
  }
  return tags;
}

PluginDescription describe_plugin(const std::string& name, const std::string& ident) {
  PluginDescription info;
  info.name = name;
  info.ident = ident;
  info.plugin_id = make_plugin_id(ident.empty() ? name : ident);
  info.short_name = plugin_short_name(name);
  info.vendor = plugin_vendor_from_name(name);
  info.type = plugin_type_from_label(name, ident);
  info.capabilities = plugin_capabilities_for(name, ident);
  return info;
}

bool plugin_matches_query(const PluginDescription& plugin, const std::string& query) {
  const std::string needle = ascii_lower(trim_copy(query));
  if (needle.empty()) {
    return true;
  }
  if (ascii_lower(plugin.name).find(needle) != std::string::npos) {
    return true;
  }
  if (ascii_lower(plugin.short_name).find(needle) != std::string::npos) {
    return true;
  }
  if (ascii_lower(plugin.ident).find(needle) != std::string::npos) {
    return true;
  }
  if (ascii_lower(plugin.vendor).find(needle) != std::string::npos) {
    return true;
  }
  if (ascii_lower(plugin.type).find(needle) != std::string::npos) {
    return true;
  }
  if (ascii_lower(plugin.plugin_id).find(needle) != std::string::npos) {
    return true;
  }
  for (const std::string& tag : plugin.capabilities) {
    if (ascii_lower(tag).find(needle) != std::string::npos) {
      return true;
    }
  }
  return false;
}

bool plugin_has_capability(const PluginDescription& plugin, const std::string& capability) {
  const std::string want = ascii_lower(capability);
  if (want.empty()) {
    return false;
  }
  for (const std::string& tag : plugin.capabilities) {
    if (ascii_lower(tag) == want) {
      return true;
    }
  }
  return false;
}

}  // namespace rpos
