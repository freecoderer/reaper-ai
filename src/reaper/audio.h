#pragma once

#include "reaper/items.h"

#include <string>
#include <vector>

namespace rpos {

std::optional<ItemInfo> create_audio_item(const std::string& track_id, const std::string& path,
                                          double start_seconds);
bool read_item_mono_pcm(const ItemInfo& item, std::vector<float>* samples, int* sample_rate);

}  // namespace rpos
