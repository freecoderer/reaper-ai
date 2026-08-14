#pragma once

#include "analysis/types.h"
#include "reaper/items.h"

#include <nlohmann/json.hpp>
#include <optional>
#include <string>

namespace rpos {

struct SourceResolveError {
  std::string code;
  std::string message;
};

std::optional<ItemInfo> resolve_analysis_source(const std::string& item_id, const std::string& track_id,
                                                SourceResolveError* error);
std::optional<SourceAnalysisResult> analyze_item(const ItemInfo& item, SourceResolveError* error);
nlohmann::json analyze_item_json(const ItemInfo& item, SourceResolveError* error);
nlohmann::json source_analysis_json(const SourceAnalysisResult& result, const ItemInfo& item);
nlohmann::json analysis_harmony_json(const AnalysisHarmony& harmony);

}  // namespace rpos
