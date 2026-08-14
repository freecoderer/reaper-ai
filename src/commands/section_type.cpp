#include "commands/section_type.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace rpos {
namespace {

std::string to_lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return value;
}

std::string slug(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (unsigned char ch : raw) {
    if (std::isalnum(ch)) {
      out.push_back(static_cast<char>(std::tolower(ch)));
    } else if (ch == '-' || ch == '_' || ch == ' ') {
      if (!out.empty() && out.back() != '_') {
        out.push_back('_');
      }
    }
  }
  while (!out.empty() && out.back() == '_') {
    out.pop_back();
  }
  return out;
}

bool contains_word(const std::string& lower_name, const char* word) {
  return lower_name.find(word) != std::string::npos;
}

}  // namespace

std::optional<std::string> normalize_section_type(const std::string& raw) {
  if (raw.empty()) {
    return std::nullopt;
  }
  std::string value = slug(raw);
  if (value == "prechorus" || value == "pre_chorus") {
    return std::string("pre_chorus");
  }
  if (value == "intro" || value == "verse" || value == "chorus" || value == "bridge" ||
      value == "outro" || value == "custom") {
    return value;
  }
  return std::nullopt;
}

std::string infer_section_type(const std::string& name) {
  const std::string lower = to_lower(name);
  if (contains_word(lower, "pre-chorus") || contains_word(lower, "prechorus") ||
      contains_word(lower, "pre chorus") || contains_word(lower, "pre_chorus")) {
    return "pre_chorus";
  }
  if (contains_word(lower, "chorus")) {
    return "chorus";
  }
  if (contains_word(lower, "verse")) {
    return "verse";
  }
  if (contains_word(lower, "intro")) {
    return "intro";
  }
  if (contains_word(lower, "bridge")) {
    return "bridge";
  }
  if (contains_word(lower, "outro")) {
    return "outro";
  }
  return "custom";
}

}  // namespace rpos
