#pragma once

#include "analysis/types.h"
#include "music/representation.h"

#include <string>
#include <vector>

namespace rpos {

inline constexpr int kGmKick = 36;
inline constexpr int kGmSnare = 38;
inline constexpr int kGmClosedHat = 42;
inline constexpr int kGmDrumChannel = 9;
inline constexpr int kBassChannel = 0;
inline constexpr int kBassMinPitch = 36;
inline constexpr int kBassMaxPitch = 52;
inline constexpr double kDefaultAccompanimentDensity = 0.55;

struct AccompanimentSpec {
  std::vector<std::string> roles;
  double density = kDefaultAccompanimentDensity;
  std::string track_name;
};

struct AccompanimentPart {
  std::string role;
  std::string track_name;
  std::vector<Note> notes;
};

struct AccompanimentResult {
  std::vector<AccompanimentPart> parts;
  Phrase phrase;
  MusicalSection section;
  std::string error;
};

std::string normalize_accompaniment_role(const std::string& role);
bool accompaniment_role_supported(const std::string& role);
std::string default_track_name_for_role(const std::string& role);
std::string validate_accompaniment_spec(const AccompanimentSpec& spec);
bool compile_accompaniment(const SourceAnalysisResult& analysis, const AccompanimentSpec& spec,
                           AccompanimentResult* out);

}  // namespace rpos
