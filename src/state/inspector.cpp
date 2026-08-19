#include "state/inspector.h"

#include "reaper/fx.h"
#include "reaper/automation.h"
#include "reaper/items.h"
#include "reaper/markers.h"
#include "reaper/midi.h"
#include "reaper/project.h"
#include "reaper/sections.h"
#include "reaper/sends.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

namespace rpos {

namespace {

nlohmann::json item_json(const ItemInfo& item) {
  nlohmann::json notes = nlohmann::json::array();
  if (item.type == "midi") {
    for (const MidiNoteInfo& note : list_item_notes(item.id)) {
      notes.push_back({
          {"id", note.id},
          {"pitch", note.pitch},
          {"velocity", note.velocity},
          {"channel", note.channel},
          {"startSeconds", note.start_seconds},
          {"lengthSeconds", note.length_seconds},
          {"startQn", note.start_qn},
          {"lengthQn", note.length_qn},
          {"startPpq", note.start_ppq},
          {"endPpq", note.end_ppq},
          {"start", {{"bar", note.start.bar}, {"beat", note.start.beat}, {"tick", note.start.tick}}},
          {"end", {{"bar", note.end.bar}, {"beat", note.end.beat}, {"tick", note.end.tick}}},
      });
    }
  }
  return {
      {"id", item.id},
      {"name", item.name},
      {"type", item.type},
      {"startSeconds", item.start_seconds},
      {"lengthSeconds", item.length_seconds},
      {"notes", std::move(notes)},
  };
}

nlohmann::json marker_json(const MarkerInfo& marker) {
  return {
      {"id", marker.id},
      {"index", marker.index},
      {"name", marker.name},
      {"positionSeconds", marker.position_seconds},
  };
}

nlohmann::json region_json(const RegionInfo& region) {
  return {
      {"id", region.id},
      {"index", region.index},
      {"name", region.name},
      {"startSeconds", region.start_seconds},
      {"endSeconds", region.end_seconds},
  };
}

}  // namespace

nlohmann::json inspect_project_state() {
  double bpm = 0.0;
  double bpi = 4.0;
  if (GetProjectTimeSignature2) {
    GetProjectTimeSignature2(nullptr, &bpm, &bpi);
  }

  int numerator = static_cast<int>(bpi);
  int denominator = 4;
  double tempo_ignored = 0.0;
  if (TimeMap_GetTimeSigAtTime) {
    TimeMap_GetTimeSigAtTime(nullptr, 0.0, &numerator, &denominator, &tempo_ignored);
  }
  if (numerator <= 0) {
    numerator = 4;
  }
  if (denominator <= 0) {
    denominator = 4;
  }

  nlohmann::json tracks = nlohmann::json::array();
  for (const TrackInfo& track : list_tracks()) {
    nlohmann::json items = nlohmann::json::array();
    for (const ItemInfo& item : list_track_items(track.id)) {
      items.push_back(item_json(item));
    }
    nlohmann::json fx = nlohmann::json::array();
    for (const FxInfo& item : list_track_fx_by_id(track.id)) {
      fx.push_back({
          {"id", item.id},
          {"index", item.index},
          {"name", item.name},
          {"ident", item.ident},
          {"pluginId", item.plugin_id},
          {"type", item.type},
          {"vendor", item.vendor},
          {"enabled", item.enabled},
      });
    }
    nlohmann::json sends = nlohmann::json::array();
    for (const SendInfo& send : list_track_sends_by_id(track.id)) {
      sends.push_back({
          {"index", send.index},
          {"destTrackId", send.dest_track_id},
          {"destName", send.dest_name},
          {"destChannel", send.dest_channel},
          {"volume", send.volume},
          {"pan", send.pan},
          {"mute", send.mute},
      });
    }
    nlohmann::json automation = nlohmann::json::array();
    for (const EnvelopeInfo& envelope : list_track_fx_envelopes_by_id(track.id)) {
      nlohmann::json points = nlohmann::json::array();
      for (const EnvelopePointInfo& point : envelope.points) {
        points.push_back({
            {"timeSeconds", point.time_seconds},
            {"value", point.value},
            {"shape", envelope_shape_name(point.shape)},
        });
      }
      automation.push_back({
          {"id", envelope.id},
          {"kind", envelope.kind},
          {"fxId", envelope.fx_id},
          {"fxIndex", envelope.fx_index},
          {"fxName", envelope.fx_name},
          {"paramIndex", envelope.param_index},
          {"paramName", envelope.param_name},
          {"points", std::move(points)},
      });
    }
    tracks.push_back({
        {"id", track.id},
        {"index", track.index},
        {"name", track.name},
        {"volume", track.volume},
        {"pan", track.pan},
        {"mute", track.mute},
        {"solo", track.solo},
        {"peakL", track.peak_l},
        {"peakR", track.peak_r},
        {"items", std::move(items)},
        {"fx", std::move(fx)},
        {"sends", std::move(sends)},
        {"automation", std::move(automation)},
    });
  }

  nlohmann::json markers = nlohmann::json::array();
  for (const MarkerInfo& marker : list_markers()) {
    markers.push_back(marker_json(marker));
  }

  nlohmann::json regions = nlohmann::json::array();
  for (const RegionInfo& region : list_regions()) {
    regions.push_back(region_json(region));
  }

  nlohmann::json sections = nlohmann::json::array();
  for (const SectionInfo& section : list_sections()) {
    sections.push_back(section_inspector_json(section));
  }

  nlohmann::json selection_track_ids = nlohmann::json::array();
  nlohmann::json selection_item_ids = nlohmann::json::array();
  for (const TrackInfo& track : list_selected_tracks()) {
    selection_track_ids.push_back(track.id);
  }
  for (const ItemInfo& item : list_selected_items()) {
    selection_item_ids.push_back(item.id);
  }
  nlohmann::json selection = {
      {"trackIds", std::move(selection_track_ids)},
      {"itemIds", std::move(selection_item_ids)},
  };
  if (GetSet_LoopTimeRange2) {
    double time_start = 0.0;
    double time_end = 0.0;
    GetSet_LoopTimeRange2(nullptr, false, false, &time_start, &time_end, false);
    selection["timeStartSeconds"] = time_start;
    selection["timeEndSeconds"] = time_end;
    selection["hasTimeSelection"] = time_end > time_start + 1e-6;
  }
  if (auto item = first_selected_item()) {
    selection["primaryItemId"] = item->id;
    selection["primaryTrackId"] = item->track_id;
  } else if (!selection["trackIds"].empty()) {
    selection["primaryTrackId"] = selection["trackIds"].front();
  }

  const TransportInfo transport = inspect_transport();
  const MasterInfo master = inspect_master();
  nlohmann::json master_fx = nlohmann::json::array();
  for (const FxInfo& fx : list_master_fx()) {
    master_fx.push_back({
        {"name", fx.name},
        {"index", fx.index},
        {"enabled", fx.enabled},
    });
  }
  return {
      {"tempo", bpm},
      {"timeSignature", {{"numerator", numerator}, {"denominator", denominator}}},
      {"lengthSeconds", project_length_seconds()},
      {"master",
       {{"mute", master.mute},
        {"volume", master.volume},
        {"peakL", master.peak_l},
        {"peakR", master.peak_r},
        {"fx", std::move(master_fx)}}},
      {"transport",
       {{"playing", transport.playing},
        {"paused", transport.paused},
        {"recording", transport.recording}}},
      {"selection", std::move(selection)},
      {"tracks", std::move(tracks)},
      {"markers", std::move(markers)},
      {"regions", std::move(regions)},
      {"sections", std::move(sections)},
  };
}

}  // namespace rpos
