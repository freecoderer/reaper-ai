#include "production/mixing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>

namespace rpos {
namespace {

constexpr double kMinVolume = 0.05;
constexpr double kMaxVolume = 4.0;
constexpr double kMinPan = -1.0;
constexpr double kMaxPan = 1.0;

double clamp_volume(double value) {
  if (!std::isfinite(value)) {
    return 1.0;
  }
  return std::min(kMaxVolume, std::max(kMinVolume, value));
}

double clamp_pan(double value) {
  if (!std::isfinite(value)) {
    return 0.0;
  }
  return std::min(kMaxPan, std::max(kMinPan, value));
}

double lerp(double from, double to, double amount) {
  return from + (to - from) * amount;
}

MixEqBand band_for_name(const std::string& band, double gain_db) {
  MixEqBand eq;
  eq.gain_db = gain_db;
  eq.enabled = true;
  eq.q = 0.7;
  const std::string key = ascii_lower(band);
  if (key == "low" || key == "bass") {
    eq.band_type = 1;
    eq.freq_hz = 120.0;
    eq.q = 0.8;
  } else if (key == "mud" || key == "boxy") {
    eq.band_type = 2;
    eq.freq_hz = 280.0;
    eq.q = 1.1;
  } else if (key == "high" || key == "air" || key == "treble") {
    eq.band_type = 3;
    eq.freq_hz = 8000.0;
    eq.q = 0.7;
  } else {
    eq.band_type = 2;
    eq.freq_hz = 3200.0;
    eq.q = 0.8;
  }
  return eq;
}

double role_target_volume(const std::string& name) {
  const std::string role = mix_role_key(name);
  if (role == "vocal" || role == "drums" || role == "kick") {
    return 1.0;
  }
  if (role == "snare") {
    return 0.9;
  }
  if (role == "bass") {
    return 0.85;
  }
  if (role == "guitar") {
    return 0.7;
  }
  if (role == "keys") {
    return 0.65;
  }
  return 0.8;
}

void add_volume(MixPlan* out, const MixTrackState& track, double volume) {
  MixAction action;
  action.kind = MixActionKind::SetVolume;
  action.track_id = track.id;
  action.volume = clamp_volume(volume);
  out->actions.push_back(action);
}

void add_pan(MixPlan* out, const MixTrackState& track, double pan) {
  MixAction action;
  action.kind = MixActionKind::SetPan;
  action.track_id = track.id;
  action.pan = clamp_pan(pan);
  out->actions.push_back(action);
}

void add_eq_band(MixPlan* out, const MixTrackState& track, const MixEqBand& eq) {
  MixAction ensure;
  ensure.kind = MixActionKind::EnsureEq;
  ensure.track_id = track.id;
  ensure.fx_name = "ReaEQ";
  out->actions.push_back(ensure);

  MixAction set_band;
  set_band.kind = MixActionKind::SetEqBand;
  set_band.track_id = track.id;
  set_band.eq = eq;
  out->actions.push_back(set_band);
}

void add_reverb_send(MixPlan* out, const MixTrackState& track, const std::string& dest_id,
                     const std::string& bus_name, double send_volume) {
  MixAction bus;
  bus.kind = MixActionKind::EnsureBus;
  bus.bus_name = bus_name.empty() ? kDefaultReverbBusName : bus_name;
  bus.dest_track_id = dest_id;
  bus.fx_name = "ReaVerbate";
  out->actions.push_back(bus);

  MixAction send;
  send.kind = MixActionKind::EnsureSend;
  send.track_id = track.id;
  send.dest_track_id = dest_id;
  send.bus_name = bus.bus_name;
  send.send_volume = std::min(1.0, std::max(0.05, send_volume));
  out->actions.push_back(send);
}

const MixTrackState* resolve_required(const std::vector<MixTrackState>& tracks, const std::string& id,
                                      const std::string& query, MixPlan* out, const char* label) {
  const std::string key = !id.empty() ? id : query;
  const MixTrackState* track = find_mix_track(tracks, key);
  if (!track) {
    out->error = std::string(label) + " track was not found.";
    return nullptr;
  }
  return track;
}

}  // namespace

std::string ascii_lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return value;
}

std::string mix_role_key(const std::string& name) {
  const std::string lowered = ascii_lower(name);
  if (lowered == "gtr" || lowered == "guitars" || lowered.find("guitar") != std::string::npos) {
    return "guitar";
  }
  if (lowered == "vox" || lowered == "voice" || lowered == "vocals" || lowered == "singer" ||
      lowered.find("vocal") != std::string::npos) {
    return "vocal";
  }
  if (lowered == "bd" || lowered == "bassdrum" || lowered == "bass drum" ||
      lowered.find("kick") != std::string::npos) {
    return "kick";
  }
  if (lowered.find("snare") != std::string::npos) {
    return "snare";
  }
  if (lowered == "drum" || lowered == "kit" || lowered.find("drum") != std::string::npos) {
    return "drums";
  }
  if (lowered == "bassline" || lowered == "basses" || lowered.find("bass") != std::string::npos) {
    return "bass";
  }
  if (lowered == "key" || lowered == "piano" || lowered == "synth" || lowered == "keys" ||
      lowered.find("piano") != std::string::npos || lowered.find("key") != std::string::npos) {
    return "keys";
  }
  return lowered;
}

int mix_name_score(const std::string& track_name, const std::string& query) {
  if (query.empty()) {
    return 0;
  }
  const std::string name = ascii_lower(track_name);
  const std::string raw = ascii_lower(query);
  const std::string role = mix_role_key(query);
  const std::string name_role = mix_role_key(track_name);
  if (name == raw) {
    return 4;
  }
  if (!role.empty() && name_role == role && (name.find(raw) != std::string::npos || name.find(role) != std::string::npos)) {
    return 3;
  }
  if (name.find(raw) != std::string::npos || name.find(role) != std::string::npos) {
    return 2;
  }
  if (name_role == role && role != raw) {
    return 1;
  }
  if ((role == "kick" && name_role == "drums") || (role == "drums" && name_role == "kick")) {
    return 1;
  }
  return 0;
}

const MixTrackState* find_mix_track(const std::vector<MixTrackState>& tracks, const std::string& id_or_query) {
  if (id_or_query.empty()) {
    return nullptr;
  }
  if (id_or_query.rfind("track_", 0) == 0) {
    for (const MixTrackState& track : tracks) {
      if (track.id == id_or_query) {
        return &track;
      }
    }
    return nullptr;
  }
  const MixTrackState* best = nullptr;
  int best_score = 0;
  for (const MixTrackState& track : tracks) {
    const int score = mix_name_score(track.name, id_or_query);
    if (score > best_score) {
      best_score = score;
      best = &track;
    } else if (score == best_score && best && score > 0) {
      if (track.name.size() < best->name.size()) {
        best = &track;
      }
    }
  }
  return best_score > 0 ? best : nullptr;
}

bool is_mix_return_track(const MixTrackState& track) {
  const std::string name = ascii_lower(track.name);
  return name.find("reverb") != std::string::npos || name.find("return") != std::string::npos ||
         name.find("bus") != std::string::npos || name == ascii_lower(kDefaultReverbBusName);
}

std::optional<MixIntent> mix_intent_from_name(const std::string& name) {
  std::string key;
  key.reserve(name.size());
  for (unsigned char c : name) {
    if (std::isalnum(c)) {
      key.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  if (key == "balance" || key == "balancetracks") {
    return MixIntent::BalanceTracks;
  }
  if (key == "adjusteq" || key == "eq") {
    return MixIntent::AdjustEq;
  }
  if (key == "compress" || key == "compresstrack") {
    return MixIntent::CompressTrack;
  }
  if (key == "setpan" || key == "pan") {
    return MixIntent::SetPan;
  }
  if (key == "createsend" || key == "send") {
    return MixIntent::CreateSend;
  }
  if (key == "setreverb" || key == "reverb") {
    return MixIntent::SetReverb;
  }
  if (key == "reducemasking" || key == "masking") {
    return MixIntent::ReduceMasking;
  }
  if (key == "movebackward" || key == "moveinstrumentbackward" || key == "backward") {
    return MixIntent::MoveBackward;
  }
  if (key == "moveforward" || key == "moveinstrumentforward" || key == "forward") {
    return MixIntent::MoveForward;
  }
  if (key == "increaseclarity" || key == "clarity") {
    return MixIntent::IncreaseClarity;
  }
  return std::nullopt;
}

const char* mix_intent_name(MixIntent intent) {
  switch (intent) {
    case MixIntent::BalanceTracks:
      return "balance";
    case MixIntent::AdjustEq:
      return "adjust_eq";
    case MixIntent::CompressTrack:
      return "compress";
    case MixIntent::SetPan:
      return "set_pan";
    case MixIntent::CreateSend:
      return "create_send";
    case MixIntent::SetReverb:
      return "set_reverb";
    case MixIntent::ReduceMasking:
      return "reduce_masking";
    case MixIntent::MoveBackward:
      return "move_backward";
    case MixIntent::MoveForward:
      return "move_forward";
    case MixIntent::IncreaseClarity:
      return "increase_clarity";
  }
  return "unknown";
}

std::string mix_undo_label(MixIntent intent) {
  switch (intent) {
    case MixIntent::BalanceTracks:
      return "AI: Mix balance";
    case MixIntent::AdjustEq:
      return "AI: Mix EQ";
    case MixIntent::CompressTrack:
      return "AI: Mix compress";
    case MixIntent::SetPan:
      return "AI: Mix pan";
    case MixIntent::CreateSend:
      return "AI: Mix send";
    case MixIntent::SetReverb:
      return "AI: Mix reverb";
    case MixIntent::ReduceMasking:
      return "AI: Mix reduce masking";
    case MixIntent::MoveBackward:
      return "AI: Mix move backward";
    case MixIntent::MoveForward:
      return "AI: Mix move forward";
    case MixIntent::IncreaseClarity:
      return "AI: Mix increase clarity";
  }
  return "AI: Mix";
}

std::string validate_mix_spec(const MixSpec& spec, bool require_resolved_target) {
  if (!std::isfinite(spec.amount) || spec.amount < 0.01 || spec.amount > 1.0) {
    return "apply_mix.amount must be between 0.01 and 1.0.";
  }
  if (spec.pan.has_value() && (*spec.pan < kMinPan || *spec.pan > kMaxPan || !std::isfinite(*spec.pan))) {
    return "apply_mix.pan must be between -1.0 and 1.0.";
  }
  if (spec.gain_db.has_value() &&
      (*spec.gain_db < -24.0 || *spec.gain_db > 24.0 || !std::isfinite(*spec.gain_db))) {
    return "apply_mix.gainDb must be between -24.0 and 24.0.";
  }
  if (!spec.band.empty()) {
    const std::string band = ascii_lower(spec.band);
    if (band != "low" && band != "bass" && band != "mud" && band != "boxy" && band != "presence" &&
        band != "high" && band != "air" && band != "treble") {
      return "apply_mix.band must be low, mud, presence, or high.";
    }
  }
  if (spec.intent == MixIntent::SetPan && !spec.pan.has_value()) {
    return "apply_mix.pan is required for set_pan.";
  }
  if (spec.intent == MixIntent::CreateSend && spec.dest_track_id.empty() && spec.dest_name.empty()) {
    return "apply_mix requires destTrackId or destName for create_send.";
  }
  if (require_resolved_target && spec.intent != MixIntent::BalanceTracks) {
    if (spec.track_id.empty() && spec.target.empty()) {
      return "apply_mix requires trackId or target.";
    }
  }
  return {};
}

bool compile_mix(const MixSpec& spec, const std::vector<MixTrackState>& tracks, MixPlan* out) {
  if (!out) {
    return false;
  }
  *out = MixPlan{};
  const std::string spec_error = validate_mix_spec(spec, spec.intent != MixIntent::BalanceTracks);
  if (!spec_error.empty()) {
    out->error = spec_error;
    return false;
  }

  if (spec.intent == MixIntent::BalanceTracks) {
    const MixTrackState* primary = nullptr;
    if (!spec.track_id.empty() || !spec.target.empty()) {
      primary = resolve_required(tracks, spec.track_id, spec.target, out, "Target");
      if (!primary) {
        return false;
      }
      out->primary_track_id = primary->id;
    }
    for (const MixTrackState& track : tracks) {
      if (is_mix_return_track(track)) {
        continue;
      }
      if (primary && track.id != primary->id) {
        continue;
      }
      add_volume(out, track, lerp(track.volume, role_target_volume(track.name), spec.amount));
    }
    if (out->actions.empty()) {
      out->error = "No tracks to balance.";
      return false;
    }
    return true;
  }

  const MixTrackState* primary =
      resolve_required(tracks, spec.track_id, spec.target, out, "Target");
  if (!primary) {
    return false;
  }
  out->primary_track_id = primary->id;

  switch (spec.intent) {
    case MixIntent::SetPan:
      add_pan(out, *primary, *spec.pan);
      return true;
    case MixIntent::MoveBackward: {
      add_volume(out, *primary, primary->volume * (1.0 - 0.5 * spec.amount));
      MixEqBand shelf = band_for_name("high", -2.5 * spec.amount);
      add_eq_band(out, *primary, shelf);
      add_reverb_send(out, *primary, spec.dest_track_id, spec.dest_name.empty() ? kDefaultReverbBusName : spec.dest_name,
                      0.15 + 0.35 * spec.amount);
      return true;
    }
    case MixIntent::MoveForward:
      add_volume(out, *primary, primary->volume * (1.0 + 0.5 * spec.amount));
      return true;
    case MixIntent::IncreaseClarity: {
      const double gain = spec.gain_db.value_or(3.5 * spec.amount);
      add_eq_band(out, *primary, band_for_name(spec.band.empty() ? "presence" : spec.band, gain));
      add_volume(out, *primary, primary->volume * (1.0 + 0.08 * spec.amount));
      return true;
    }
    case MixIntent::AdjustEq: {
      const double gain = spec.gain_db.value_or(3.0 * spec.amount);
      add_eq_band(out, *primary, band_for_name(spec.band.empty() ? "presence" : spec.band, gain));
      return true;
    }
    case MixIntent::CompressTrack: {
      MixAction ensure;
      ensure.kind = MixActionKind::EnsureComp;
      ensure.track_id = primary->id;
      ensure.fx_name = "ReaComp";
      out->actions.push_back(ensure);
      MixAction thresh;
      thresh.kind = MixActionKind::SetFxParam;
      thresh.track_id = primary->id;
      thresh.fx_name = "ReaComp";
      thresh.param_name = "thresh";
      thresh.param_value = -12.0 - 10.0 * spec.amount;
      out->actions.push_back(thresh);
      MixAction ratio;
      ratio.kind = MixActionKind::SetFxParam;
      ratio.track_id = primary->id;
      ratio.fx_name = "ReaComp";
      ratio.param_name = "ratio";
      ratio.param_value = 2.0 + 3.0 * spec.amount;
      out->actions.push_back(ratio);
      return true;
    }
    case MixIntent::SetReverb:
      add_reverb_send(out, *primary, spec.dest_track_id,
                      spec.dest_name.empty() ? kDefaultReverbBusName : spec.dest_name, 0.2 + 0.4 * spec.amount);
      return true;
    case MixIntent::CreateSend: {
      MixAction send;
      send.kind = MixActionKind::EnsureSend;
      send.track_id = primary->id;
      send.dest_track_id = spec.dest_track_id;
      send.bus_name = spec.dest_name;
      send.send_volume = 0.2 + 0.3 * spec.amount;
      out->actions.push_back(send);
      out->dest_track_id = spec.dest_track_id;
      return true;
    }
    case MixIntent::ReduceMasking: {
      const MixTrackState* other = nullptr;
      if (!spec.other_track_id.empty() || !spec.other.empty()) {
        other = resolve_required(tracks, spec.other_track_id, spec.other, out, "Other");
      } else {
        const std::string role = mix_role_key(primary->name);
        const char* guess = (role == "bass") ? "kick" : (role == "kick" || role == "drums") ? "bass" : "bass";
        other = find_mix_track(tracks, guess);
        if (!other) {
          other = find_mix_track(tracks, role == "vocal" ? "guitar" : "drums");
        }
      }
      if (!other || other->id == primary->id) {
        out->error = "ReduceMasking needs a second track (for example bass and kick).";
        return false;
      }
      out->other_track_id = other->id;
      add_pan(out, *primary, clamp_pan(primary->pan - 0.22 * spec.amount));
      add_pan(out, *other, clamp_pan(other->pan + 0.22 * spec.amount));
      const MixTrackState* eq_target = mix_role_key(primary->name) == "bass" ? primary : other;
      if (mix_role_key(other->name) == "bass") {
        eq_target = other;
      }
      MixEqBand dip = band_for_name("mud", -4.0 * spec.amount);
      dip.freq_hz = 80.0;
      dip.band_type = 2;
      add_eq_band(out, *eq_target, dip);
      return true;
    }
    case MixIntent::BalanceTracks:
      break;
  }
  out->error = "Unknown mix intent.";
  return false;
}

}  // namespace rpos
