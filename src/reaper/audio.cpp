#include "reaper/audio.h"

#include "reaper/ids.h"
#include "reaper/project.h"
#include "reaper/undo.h"
#include "extension/api_defs.h"
#include <reaper_plugin.h>
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#ifndef UNDO_STATE_ITEMS
#define UNDO_STATE_ITEMS 4
#endif

namespace rpos {
namespace {

constexpr int kAnalysisSampleRate = 22050;
constexpr int kMaxAnalysisSeconds = 30;

bool file_exists(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return in.good();
}

}  // namespace

std::optional<ItemInfo> create_audio_item(const std::string& track_id, const std::string& path,
                                          double start_seconds) {
  MediaTrack* track = find_track_by_id(track_id, nullptr);
  if (!track || !AddMediaItemToTrack || !AddTakeToMediaItem || !PCM_Source_CreateFromFile ||
      !SetMediaItemTake_Source || !SetMediaItemInfo_Value) {
    return std::nullopt;
  }
  if (!file_exists(path)) {
    return std::nullopt;
  }

  MediaItem* item = nullptr;
  {
    UndoBlock undo("AI: Create audio item", UNDO_STATE_ITEMS);
    item = AddMediaItemToTrack(track);
    if (!item) {
      return std::nullopt;
    }
    MediaItem_Take* take = AddTakeToMediaItem(item);
    if (!take) {
      return std::nullopt;
    }
    PCM_source* source = PCM_Source_CreateFromFile(path.c_str());
    if (!source) {
      return std::nullopt;
    }
    if (!SetMediaItemTake_Source(take, source)) {
      return std::nullopt;
    }
    bool length_is_qn = false;
    double length = GetMediaSourceLength ? GetMediaSourceLength(source, &length_is_qn) : 0.0;
    if (length_is_qn && TimeMap2_QNToTime && TimeMap2_timeToQN) {
      const double start_qn = TimeMap2_timeToQN(nullptr, start_seconds);
      length = TimeMap2_QNToTime(nullptr, start_qn + length) - start_seconds;
    }
    if (!std::isfinite(length) || length < 0.001) {
      length = 0.001;
    }
    SetMediaItemInfo_Value(item, "D_POSITION", start_seconds);
    SetMediaItemInfo_Value(item, "D_LENGTH", length);
    if (UpdateItemInProject) {
      UpdateItemInProject(item);
    }
    refresh_reaper_ui();
  }

  ItemInfo info = find_item_info(make_item_id(item)).value_or(ItemInfo{});
  if (info.id.empty()) {
    return std::nullopt;
  }
  return info;
}

bool read_item_mono_pcm(const ItemInfo& item, std::vector<float>* samples, int* sample_rate) {
  if (!samples || !sample_rate) {
    return false;
  }
  samples->clear();
  *sample_rate = kAnalysisSampleRate;
  MediaItem* media_item = find_item_by_id(item.id);
  if (!media_item || !GetActiveTake || !GetMediaItemTake_Source) {
    return false;
  }
  MediaItem_Take* take = GetActiveTake(media_item);
  if (!take) {
    return false;
  }
  PCM_source* source = GetMediaItemTake_Source(take);
  if (!source) {
    return false;
  }

  double startoffs = 0.0;
  double playrate = 1.0;
  if (GetMediaItemTakeInfo_Value) {
    startoffs = GetMediaItemTakeInfo_Value(take, "D_STARTOFFS");
    playrate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
  }
  if (!std::isfinite(playrate) || playrate < 1e-6) {
    playrate = 1.0;
  }

  const double length = (std::min)(item.length_seconds, static_cast<double>(kMaxAnalysisSeconds));
  if (length < 0.001) {
    return false;
  }
  const int nch = (std::max)(1, source->GetNumChannels());
  const int nsamp = (std::max)(1, static_cast<int>(std::ceil(length * kAnalysisSampleRate)));
  std::vector<ReaSample> interleaved(static_cast<std::size_t>(nsamp) * static_cast<std::size_t>(nch), 0.0);

  PCM_source_transfer_t block{};
  std::memset(&block, 0, sizeof(block));
  block.time_s = startoffs;
  block.samplerate = kAnalysisSampleRate;
  block.nch = nch;
  block.length = nsamp;
  block.samples = interleaved.data();
  source->GetSamples(&block);

  samples->resize(static_cast<std::size_t>(nsamp), 0.0f);
  for (int i = 0; i < nsamp; ++i) {
    double mix = 0.0;
    for (int ch = 0; ch < nch; ++ch) {
      mix += interleaved[static_cast<std::size_t>(i * nch + ch)];
    }
    (*samples)[static_cast<std::size_t>(i)] = static_cast<float>(mix / static_cast<double>(nch));
  }
  (void)playrate;
  return true;
}

}  // namespace rpos
