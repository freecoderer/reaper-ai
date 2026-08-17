#include "reaper/automation.h"

#include "reaper/ids.h"
#include "reaper/project.h"
#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace rpos {
namespace {

constexpr int kMaxEnvelopePoints = 256;
constexpr int kMaxFxParams = 4096;

double envelope_to_normalized(TrackEnvelope* envelope, double value) {
  if (!envelope || !GetEnvelopeScalingMode || !ScaleFromEnvelopeMode) {
    return value;
  }
  return ScaleFromEnvelopeMode(GetEnvelopeScalingMode(envelope), value);
}

double normalized_to_envelope(TrackEnvelope* envelope, double value) {
  const double clamped = std::min(1.0, std::max(0.0, value));
  if (!envelope || !GetEnvelopeScalingMode || !ScaleToEnvelopeMode) {
    return clamped;
  }
  return ScaleToEnvelopeMode(GetEnvelopeScalingMode(envelope), clamped);
}

}  // namespace

std::string make_fx_envelope_id(const std::string& fx_id, int param_index) {
  if (fx_id.empty() || param_index < 0) {
    return {};
  }
  return "env_" + fx_id + "_p" + std::to_string(param_index);
}

TrackEnvelope* get_fx_param_envelope(MediaTrack* track, int fx_index, int param_index, bool create) {
  if (!track || fx_index < 0 || param_index < 0 || !GetFXEnvelope) {
    return nullptr;
  }
  return GetFXEnvelope(track, fx_index, param_index, create);
}

bool arm_envelope(TrackEnvelope* envelope) {
  if (!envelope || !GetSetEnvelopeInfo_String) {
    return envelope != nullptr;
  }
  char one[] = "1";
  GetSetEnvelopeInfo_String(envelope, "ACTIVE", one, true);
  GetSetEnvelopeInfo_String(envelope, "ARM", one, true);
  GetSetEnvelopeInfo_String(envelope, "VISIBLE", one, true);
  return true;
}

std::vector<EnvelopePointInfo> list_envelope_points(TrackEnvelope* envelope) {
  std::vector<EnvelopePointInfo> points;
  if (!envelope || !CountEnvelopePoints || !GetEnvelopePoint) {
    return points;
  }
  const int count = CountEnvelopePoints(envelope);
  points.reserve(static_cast<std::size_t>((std::min)(count, kMaxEnvelopePoints)));
  for (int i = 0; i < count && i < kMaxEnvelopePoints; ++i) {
    EnvelopePointInfo point;
    int shape = 0;
    if (!GetEnvelopePoint(envelope, i, &point.time_seconds, &point.value, &shape, nullptr, nullptr)) {
      continue;
    }
    point.shape = shape;
    point.value = envelope_to_normalized(envelope, point.value);
    points.push_back(point);
  }
  return points;
}

bool replace_envelope_points(TrackEnvelope* envelope, double start_seconds, double end_seconds,
                             const std::vector<EnvelopePointInfo>& points, bool replace) {
  if (!envelope || points.empty() || !InsertEnvelopePoint) {
    return false;
  }
  arm_envelope(envelope);
  if (replace && DeleteEnvelopePointRange) {
    const double lo = std::min(start_seconds, end_seconds) - 1e-4;
    const double hi = std::max(start_seconds, end_seconds) + 1e-4;
    DeleteEnvelopePointRange(envelope, lo, hi);
  }
  bool nosort = true;
  bool ok = true;
  for (const EnvelopePointInfo& point : points) {
    if (!std::isfinite(point.time_seconds) || !std::isfinite(point.value)) {
      continue;
    }
    const double value = normalized_to_envelope(envelope, point.value);
    if (!InsertEnvelopePoint(envelope, point.time_seconds, value, point.shape, 0.0, false, &nosort)) {
      ok = false;
    }
  }
  if (Envelope_SortPoints) {
    Envelope_SortPoints(envelope);
  }
  return ok;
}

std::optional<EnvelopeInfo> inspect_fx_param_envelope(MediaTrack* track, int fx_index, int param_index,
                                                      bool create) {
  auto fx = inspect_track_fx(track, fx_index);
  auto param = inspect_track_fx_param(track, fx_index, param_index);
  if (!fx || !param) {
    return std::nullopt;
  }
  TrackEnvelope* envelope = get_fx_param_envelope(track, fx_index, param_index, create);
  if (!envelope) {
    return std::nullopt;
  }
  EnvelopeInfo info;
  info.kind = "fx_param";
  info.track_id = make_track_id(track);
  info.fx_id = fx->id;
  info.fx_index = fx->index;
  info.fx_name = fx->name;
  info.param_index = param->index;
  info.param_name = param->name;
  info.id = make_fx_envelope_id(fx->id, param->index);
  info.points = list_envelope_points(envelope);
  return info;
}

std::vector<EnvelopeInfo> list_track_fx_envelopes(MediaTrack* track) {
  std::vector<EnvelopeInfo> rows;
  if (!track) {
    return rows;
  }
  for (const FxInfo& fx : list_track_fx(track)) {
    const std::vector<FxParamInfo> params = list_track_fx_params(track, fx.index);
    for (const FxParamInfo& param : params) {
      if (param.index < 0 || param.index >= kMaxFxParams) {
        continue;
      }
      TrackEnvelope* envelope = get_fx_param_envelope(track, fx.index, param.index, false);
      if (!envelope) {
        continue;
      }
      EnvelopeInfo info;
      info.kind = "fx_param";
      info.track_id = make_track_id(track);
      info.fx_id = fx.id;
      info.fx_index = fx.index;
      info.fx_name = fx.name;
      info.param_index = param.index;
      info.param_name = param.name;
      info.id = make_fx_envelope_id(fx.id, param.index);
      info.points = list_envelope_points(envelope);
      if (info.points.empty()) {
        continue;
      }
      rows.push_back(std::move(info));
      if (rows.size() >= 64) {
        return rows;
      }
    }
  }
  return rows;
}

std::vector<EnvelopeInfo> list_track_fx_envelopes_by_id(const std::string& track_id) {
  return list_track_fx_envelopes(find_track_by_id(track_id));
}

}  // namespace rpos
