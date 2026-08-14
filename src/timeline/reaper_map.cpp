#include "timeline/reaper_map.h"

#include "extension/api_defs.h"
#include <reaper_plugin_functions.h>

#include <cmath>
#include <vector>

namespace rpos {
namespace {

bool time_map_ready() {
  return TimeMap2_beatsToTime && TimeMap2_timeToBeats && TimeMap2_timeToQN && TimeMap2_QNToTime &&
         TimeMap_GetTimeSigAtTime;
}

}  // namespace

TimeSignature project_time_signature_at(double seconds) {
  TimeSignature ts;
  if (!TimeMap_GetTimeSigAtTime) {
    return ts;
  }
  double tempo = 0.0;
  TimeMap_GetTimeSigAtTime(nullptr, seconds, &ts.numerator, &ts.denominator, &tempo);
  if (ts.numerator <= 0) {
    ts.numerator = 4;
  }
  if (ts.denominator <= 0) {
    ts.denominator = 4;
  }
  return ts;
}

double project_tempo_at(double seconds) {
  int numerator = 4;
  int denominator = 4;
  double tempo = 0.0;
  if (TimeMap_GetTimeSigAtTime) {
    TimeMap_GetTimeSigAtTime(nullptr, seconds, &numerator, &denominator, &tempo);
  }
  if (tempo <= 1e-6 && GetProjectTimeSignature2) {
    double bpi = 4.0;
    GetProjectTimeSignature2(nullptr, &tempo, &bpi);
  }
  if (tempo <= 1e-6) {
    tempo = 120.0;
  }
  return tempo;
}

std::vector<double> project_beat_times(double start_seconds, double end_seconds) {
  std::vector<double> beats;
  if (end_seconds <= start_seconds + 1e-9 || !TimeMap2_timeToQN || !TimeMap2_QNToTime) {
    return beats;
  }
  const double start_qn = project_seconds_to_qn(start_seconds);
  const double end_qn = project_seconds_to_qn(end_seconds);
  const TimeSignature ts = project_time_signature_at(start_seconds);
  double step_qn = 4.0 / static_cast<double>(ts.denominator > 0 ? ts.denominator : 4);
  if (step_qn <= 1e-9) {
    step_qn = 1.0;
  }
  double qn = std::floor(start_qn / step_qn + 1e-8) * step_qn;
  if (qn < start_qn - 1e-6) {
    qn += step_qn;
  }
  int guard = 0;
  while (qn < end_qn - 1e-8 && guard++ < 20000) {
    beats.push_back(project_qn_to_seconds(qn));
    qn += step_qn;
  }
  return beats;
}

double project_seconds_to_qn(double seconds) {
  if (!TimeMap2_timeToQN) {
    return 0.0;
  }
  return TimeMap2_timeToQN(nullptr, seconds);
}

double project_qn_to_seconds(double qn) {
  if (!TimeMap2_QNToTime) {
    return 0.0;
  }
  return TimeMap2_QNToTime(nullptr, qn);
}

double project_musical_to_seconds(const MusicalPosition& pos) {
  if (!TimeMap2_beatsToTime || !TimeMap_GetTimeSigAtTime) {
    return 0.0;
  }
  int measure = pos.bar < 1 ? 0 : pos.bar - 1;
  const double measure_start = TimeMap2_beatsToTime(nullptr, 0.0, &measure);
  const TimeSignature ts = project_time_signature_at(measure_start);
  const double beat_ticks = ticks_per_beat(ts.denominator);
  const int beat = pos.beat < 1 ? 1 : pos.beat;
  const int tick = pos.tick < 0 ? 0 : pos.tick;
  const double beats_into_measure = static_cast<double>(beat - 1) +
                                    (beat_ticks > 0.0 ? static_cast<double>(tick) / beat_ticks : 0.0);
  return TimeMap2_beatsToTime(nullptr, beats_into_measure, &measure);
}

MusicalPosition project_seconds_to_musical(double seconds) {
  MusicalPosition pos;
  if (!TimeMap2_timeToBeats) {
    return pos;
  }
  int measures = 0;
  int cml = 4;
  double fullbeats = 0.0;
  int cdenom = 4;
  double beats_in_measure = TimeMap2_timeToBeats(nullptr, seconds, &measures, &cml, &fullbeats, &cdenom);
  if (cml <= 0) {
    cml = 4;
  }
  if (cdenom <= 0) {
    cdenom = 4;
  }
  const double beat_ticks = ticks_per_beat(cdenom);
  if (!std::isfinite(beats_in_measure) || beats_in_measure < 0.0) {
    beats_in_measure = 0.0;
  }

  int beat_index = static_cast<int>(std::floor(beats_in_measure + 1e-9));
  double frac = beats_in_measure - static_cast<double>(beat_index);
  if (frac < 0.0) {
    frac = 0.0;
  }
  int tick = static_cast<int>(std::llround(frac * beat_ticks));
  if (beat_ticks > 0.0 && tick >= static_cast<int>(std::llround(beat_ticks))) {
    tick = 0;
    beat_index += 1;
  }
  if (beat_index >= cml) {
    beat_index -= cml;
    measures += 1;
  }
  if (measures < 0) {
    measures = 0;
  }
  pos.bar = measures + 1;
  pos.beat = beat_index + 1;
  pos.tick = tick;
  return pos;
}

std::optional<ResolvedTimeRange> resolve_time_range(const TimeSpec& spec) {
  if (!time_map_ready()) {
    return std::nullopt;
  }

  ResolvedTimeRange resolved;
  if (spec.start.bar.has_value()) {
    MusicalPosition start;
    start.bar = *spec.start.bar;
    start.beat = spec.start.beat.value_or(1);
    start.tick = spec.start.tick.value_or(0);
    resolved.start_seconds = project_musical_to_seconds(start);
  } else if (spec.start_seconds.has_value()) {
    resolved.start_seconds = *spec.start_seconds;
  } else {
    return std::nullopt;
  }

  resolved.start_qn = project_seconds_to_qn(resolved.start_seconds);
  resolved.start = project_seconds_to_musical(resolved.start_seconds);
  const TimeSignature ts = project_time_signature_at(resolved.start_seconds);

  if (spec.length_seconds.has_value()) {
    resolved.length_seconds = *spec.length_seconds;
    const double end_seconds = resolved.start_seconds + resolved.length_seconds;
    resolved.length_qn = project_seconds_to_qn(end_seconds) - resolved.start_qn;
  } else {
    if (spec.length_qn.has_value()) {
      resolved.length_qn = *spec.length_qn;
    } else if (spec.length_beats.has_value()) {
      resolved.length_qn = beats_to_qn(*spec.length_beats, ts.denominator);
    } else if (spec.length_bars.has_value()) {
      resolved.length_qn = bars_to_qn(*spec.length_bars, ts);
    } else {
      return std::nullopt;
    }
    const double end_qn = resolved.start_qn + resolved.length_qn;
    const double end_seconds = project_qn_to_seconds(end_qn);
    resolved.length_seconds = end_seconds - resolved.start_seconds;
  }

  if (!std::isfinite(resolved.start_seconds) || !std::isfinite(resolved.length_seconds) ||
      resolved.length_seconds <= 0.0) {
    return std::nullopt;
  }

  const double end_seconds = resolved.start_seconds + resolved.length_seconds;
  resolved.end = project_seconds_to_musical(end_seconds);
  if (resolved.length_qn <= 0.0) {
    resolved.length_qn = project_seconds_to_qn(end_seconds) - resolved.start_qn;
  }
  return resolved;
}

}  // namespace rpos
