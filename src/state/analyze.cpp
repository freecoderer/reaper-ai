#include "state/analyze.h"

#include "analysis/types.h"
#include "protocol/messages.h"
#include "reaper/audio.h"
#include "reaper/midi.h"
#include "reaper/project.h"
#include "timeline/reaper_map.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace rpos {
namespace {

nlohmann::json musical_json(const MusicalPosition& pos) {
  return {{"bar", pos.bar}, {"beat", pos.beat}, {"tick", pos.tick}};
}

void attach_timeline(nlohmann::json& point, double seconds) {
  point["qn"] = project_seconds_to_qn(seconds);
  point["start"] = musical_json(project_seconds_to_musical(seconds));
}

}  // namespace

nlohmann::json analysis_harmony_json(const AnalysisHarmony& harmony) {
  nlohmann::json chords = nlohmann::json::array();
  for (const AnalysisChordEvent& chord : harmony.chords) {
    nlohmann::json pcs = nlohmann::json::array();
    for (int pc : chord.pitch_classes) {
      pcs.push_back(pc);
    }
    chords.push_back({
        {"startSeconds", chord.start_seconds},
        {"lengthSeconds", chord.length_seconds},
        {"root", chord.root_name},
        {"rootPc", chord.root_pc},
        {"quality", chord.quality},
        {"symbol", chord.symbol},
        {"confidence", chord.confidence},
        {"pitchClasses", std::move(pcs)},
    });
  }
  return {
      {"key",
       {{"root", harmony.key_root},
        {"mode", harmony.mode},
        {"pitchClass", harmony.key_pc},
        {"confidence", harmony.key_confidence}}},
      {"chords", std::move(chords)},
  };
}

namespace {

nlohmann::json result_to_json(const SourceAnalysisResult& result, const ItemInfo& item) {
  nlohmann::json onsets = nlohmann::json::array();
  const std::size_t onset_cap = (std::min)(result.onsets.size(), static_cast<std::size_t>(2000));
  for (std::size_t i = 0; i < onset_cap; ++i) {
    const AnalysisOnset& onset = result.onsets[i];
    nlohmann::json point = {
        {"seconds", onset.seconds},
        {"strength", onset.strength},
        {"confidence", onset.confidence},
    };
    attach_timeline(point, onset.seconds);
    onsets.push_back(std::move(point));
  }

  nlohmann::json dynamics = nlohmann::json::array();
  std::size_t stride = 1;
  if (result.dynamics.size() > 1500) {
    stride = result.dynamics.size() / 1500 + 1;
  }
  for (std::size_t i = 0; i < result.dynamics.size(); i += stride) {
    const AnalysisDynamicsPoint& dyn = result.dynamics[i];
    nlohmann::json point = {{"seconds", dyn.seconds}, {"value", dyn.value}};
    attach_timeline(point, dyn.seconds);
    dynamics.push_back(std::move(point));
  }

  std::vector<double> beat_times = result.beat_seconds;
  if (beat_times.empty()) {
    beat_times = project_beat_times(result.start_seconds, result.start_seconds + result.length_seconds);
  }
  nlohmann::json beats = nlohmann::json::array();
  const double beat_confidence = result.source_kind == "midi" ? 1.0 : result.bpm_confidence;
  for (double seconds : beat_times) {
    const MusicalPosition pos = project_seconds_to_musical(seconds);
    beats.push_back({
        {"seconds", seconds},
        {"qn", project_seconds_to_qn(seconds)},
        {"bar", pos.bar},
        {"beat", pos.beat},
        {"tick", pos.tick},
        {"downbeat", pos.beat == 1 && pos.tick == 0},
        {"confidence", beat_confidence},
    });
  }

  nlohmann::json notes = nlohmann::json::array();
  if (result.source_kind == "midi") {
    for (const MidiSourceEvent& note : result.notes) {
      nlohmann::json point = {
          {"pitch", note.pitch},
          {"velocity", note.velocity},
          {"startSeconds", note.start_seconds},
          {"lengthSeconds", note.length_seconds},
          {"confidence", 1.0},
      };
      attach_timeline(point, note.start_seconds);
      notes.push_back(std::move(point));
    }
  }

  nlohmann::json harmony = analysis_harmony_json(result.harmony);
  for (auto& chord : harmony["chords"]) {
    attach_timeline(chord, chord.value("startSeconds", 0.0));
  }

  return {
      {"sourceKind", result.source_kind},
      {"itemId", item.id},
      {"trackId", item.track_id},
      {"name", item.name},
      {"startSeconds", result.start_seconds},
      {"lengthSeconds", result.length_seconds},
      {"tempo",
       {{"bpm", result.bpm},
        {"confidence", result.bpm_confidence},
        {"source", result.tempo_source},
        {"projectBpm", result.project_bpm}}},
      {"timeSignature", {{"numerator", result.numerator}, {"denominator", result.denominator}}},
      {"beats", std::move(beats)},
      {"onsets", std::move(onsets)},
      {"dynamics", std::move(dynamics)},
      {"groove",
       {{"noteCount", result.groove.note_count},
        {"onsetCount", result.groove.onset_count},
        {"meanIoiSeconds", result.groove.mean_ioi_seconds},
        {"ioiStdSeconds", result.groove.ioi_std_seconds},
        {"densityPerBar", result.groove.density_per_bar}}},
      {"harmony", std::move(harmony)},
      {"notes", std::move(notes)},
  };
}

}  // namespace

std::optional<ItemInfo> resolve_analysis_source(const std::string& item_id, const std::string& track_id,
                                                SourceResolveError* error) {
  auto fail = [&](const char* code, const char* message) -> std::optional<ItemInfo> {
    if (error) {
      error->code = code;
      error->message = message;
    }
    return std::nullopt;
  };

  if (!item_id.empty()) {
    auto item = find_item_info(item_id);
    if (!item) {
      return fail(kErrorItemNotFound, "Item does not exist.");
    }
    return item;
  }

  if (!track_id.empty()) {
    if (!find_track_info(track_id)) {
      return fail(kErrorTrackNotFound, "Track does not exist.");
    }
    const std::vector<ItemInfo> items = list_track_items(track_id);
    if (items.empty()) {
      return fail(kErrorNoSource, "Track has no items to analyze.");
    }
    return items.front();
  }

  if (auto selected = first_selected_item()) {
    return selected;
  }
  if (auto selected_track_item = first_item_on_selected_track()) {
    return selected_track_item;
  }
  return fail(kErrorNoSource, "No itemId, trackId, or selected item/track to analyze.");
}

std::optional<SourceAnalysisResult> analyze_item(const ItemInfo& item, SourceResolveError* error) {
  auto fail = [&](const char* code, const char* message) -> std::optional<SourceAnalysisResult> {
    if (error) {
      error->code = code;
      error->message = message;
    }
    return std::nullopt;
  };

  if (item.type == "empty") {
    return fail(kErrorEmptyItem, "Item has no take to analyze.");
  }

  AnalysisContext ctx;
  ctx.start_seconds = item.start_seconds;
  ctx.length_seconds = item.length_seconds;
  ctx.project_bpm = project_tempo_at(item.start_seconds);
  const TimeSignature ts = project_time_signature_at(item.start_seconds);
  ctx.numerator = ts.numerator;
  ctx.denominator = ts.denominator;

  SourceAnalysisResult result;
  if (item.type == "midi") {
    const std::vector<MidiNoteInfo> notes = list_item_notes(item.id);
    std::vector<MidiSourceEvent> events;
    events.reserve(notes.size());
    for (const MidiNoteInfo& note : notes) {
      MidiSourceEvent event;
      event.start_seconds = note.start_seconds;
      event.length_seconds = note.length_seconds;
      event.pitch = note.pitch;
      event.velocity = note.velocity;
      events.push_back(event);
    }
    result = analyze_midi_source(events, ctx);
  } else {
    std::vector<float> samples;
    int sample_rate = 0;
    if (!read_item_mono_pcm(item, &samples, &sample_rate)) {
      return fail(kErrorAudioRead, "Could not read audio samples from the item.");
    }
    result = analyze_audio_source(samples.data(), static_cast<int>(samples.size()), sample_rate, ctx);
  }

  if (result.beat_seconds.empty()) {
    result.beat_seconds = project_beat_times(result.start_seconds, result.start_seconds + result.length_seconds);
  }
  return result;
}

nlohmann::json source_analysis_json(const SourceAnalysisResult& result, const ItemInfo& item) {
  return result_to_json(result, item);
}

nlohmann::json analyze_item_json(const ItemInfo& item, SourceResolveError* error) {
  auto analyzed = analyze_item(item, error);
  if (!analyzed) {
    return {};
  }
  return result_to_json(*analyzed, item);
}

}  // namespace rpos
