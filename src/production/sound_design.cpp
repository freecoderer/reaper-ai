#include "production/sound_design.h"

#include "production/mixing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace rpos {
namespace {

constexpr double kMinVolume = 0.05;
constexpr double kMaxVolume = 4.0;

double clamp_volume(double value) {
  if (!std::isfinite(value)) {
    return 1.0;
  }
  return std::min(kMaxVolume, std::max(kMinVolume, value));
}

bool has_any_capability(const PluginDescription& plugin, const std::vector<std::string>& capabilities) {
  for (const std::string& cap : capabilities) {
    if (plugin_has_capability(plugin, cap)) {
      return true;
    }
  }
  return false;
}

PluginDescription description_from_track_fx(const SoundTrackFx& fx) {
  PluginDescription info = describe_plugin(fx.name, fx.ident);
  if (!fx.plugin_id.empty()) {
    info.plugin_id = fx.plugin_id;
  }
  if (!fx.type.empty()) {
    info.type = fx.type;
  }
  if (!fx.vendor.empty()) {
    info.vendor = fx.vendor;
  }
  if (!fx.capabilities.empty()) {
    info.capabilities = fx.capabilities;
  }
  return info;
}

bool uses_reaeq(const PluginDescription& plugin) {
  const std::string blob = ascii_lower(plugin.short_name + " " + plugin.name + " " + plugin.ident);
  return blob.find("reaeq") != std::string::npos;
}

const SoundTrackState* resolve_required(const std::vector<SoundTrackState>& tracks, const std::string& id,
                                        const std::string& query, SoundPlan* out, const char* label) {
  const std::string key = !id.empty() ? id : query;
  const SoundTrackState* track = find_sound_track(tracks, key);
  if (!track) {
    out->error = std::string(label) + " track was not found.";
    return nullptr;
  }
  return track;
}

void add_slot(SoundPlan* out, const PickedPlugin& picked, const std::string& capability) {
  SoundChainSlot slot;
  slot.plugin_id = picked.plugin.plugin_id;
  slot.name = picked.plugin.name;
  slot.short_name = picked.plugin.short_name.empty() ? picked.plugin.name : picked.plugin.short_name;
  slot.capability = capability;
  slot.reuse = picked.already_on_track;
  out->slots.push_back(slot);
}

void add_ensure(SoundPlan* out, const SoundTrackState& track, const PickedPlugin& picked,
                const std::string& capability) {
  SoundAction action;
  action.kind = SoundActionKind::EnsureFx;
  action.track_id = track.id;
  action.plugin_id = picked.plugin.plugin_id;
  action.plugin_name = picked.plugin.name;
  action.short_name = picked.plugin.short_name;
  action.ident = picked.plugin.ident;
  action.capability = capability;
  action.reuse = picked.already_on_track;
  out->actions.push_back(action);
  add_slot(out, picked, capability);
}

void add_bind(SoundPlan* out, const SoundTrackState& track, const PickedPlugin& picked,
              const std::string& capability, const std::string& role, double amount) {
  SoundAction action;
  action.kind = SoundActionKind::BindParam;
  action.track_id = track.id;
  action.plugin_id = picked.plugin.plugin_id;
  action.plugin_name = picked.plugin.name;
  action.short_name = picked.plugin.short_name;
  action.ident = picked.plugin.ident;
  action.capability = capability;
  action.param_role = role;
  action.normalized = param_role_target_normalized(role, amount);
  out->actions.push_back(action);
}

void add_eq_band(SoundPlan* out, const SoundTrackState& track, const SoundEqBand& eq) {
  SoundAction action;
  action.kind = SoundActionKind::SetEqBand;
  action.track_id = track.id;
  action.capability = "eq";
  action.eq = eq;
  out->actions.push_back(action);
}

bool add_capability_fx(SoundPlan* out, const SoundTrackState& track, const std::vector<PluginDescription>& catalog,
                       const std::string& constraint, const std::vector<std::string>& capabilities,
                       const char* label, bool required, const std::vector<std::pair<std::string, double>>& binds) {
  auto picked = pick_plugin_by_capability(capabilities, &track, catalog, constraint);
  if (!picked) {
    if (!required) {
      return true;
    }
    if (!constraint.empty()) {
      out->error = std::string("No installed plugin matching '") + constraint + "' provides " + label + ".";
    } else {
      out->error = std::string("No installed plugin provides ") + label + ".";
    }
    return false;
  }
  add_ensure(out, track, *picked, label);
  for (const auto& bind : binds) {
    add_bind(out, track, *picked, label, bind.first, bind.second);
  }
  return true;
}

}  // namespace

bool plugin_usable_in_chain(const PluginDescription& plugin) {
  if (plugin.type == "video" || plugin.type == "container" || plugin.type == "instrument") {
    return false;
  }
  return !plugin_has_capability(plugin, "instrument");
}

std::optional<PickedPlugin> pick_plugin_by_capability(const std::vector<std::string>& capabilities,
                                                      const SoundTrackState* track,
                                                      const std::vector<PluginDescription>& catalog,
                                                      const std::string& constraint) {
  std::optional<PickedPlugin> best;
  int best_score = -1;

  auto consider = [&](const PluginDescription& plugin, bool on_track, int fx_index) {
    if (!plugin_usable_in_chain(plugin) || !has_any_capability(plugin, capabilities)) {
      return;
    }
    if (!constraint.empty() && !plugin_matches_query(plugin, constraint)) {
      return;
    }
    int score = 1;
    if (on_track) {
      score += 100;
    }
    if (ascii_lower(plugin.vendor) == "cockos") {
      score += 20;
    }
    const std::string short_name = ascii_lower(plugin.short_name);
    if (short_name.rfind("rea", 0) == 0) {
      score += 10;
    }
    if (score > best_score) {
      best_score = score;
      PickedPlugin picked;
      picked.plugin = plugin;
      picked.already_on_track = on_track;
      picked.track_fx_index = fx_index;
      best = picked;
    }
  };

  if (track) {
    for (const SoundTrackFx& fx : track->fx) {
      consider(description_from_track_fx(fx), true, fx.index);
    }
  }
  for (const PluginDescription& plugin : catalog) {
    consider(plugin, false, -1);
  }
  return best;
}

int param_role_score(const std::string& param_name, const std::string& role) {
  const std::string n = ascii_lower(param_name);
  if (n.find("bypass") != std::string::npos || n.find("delta") != std::string::npos) {
    return -1;
  }
  const std::string want = ascii_lower(role);
  if (want == "wet") {
    if (n == "wet") {
      return 10;
    }
    if (n.find("wet") != std::string::npos) {
      return 8;
    }
    if (n == "mix" || n.find("mix") != std::string::npos) {
      return 5;
    }
    return -1;
  }
  if (want == "decay") {
    if (n.find("predelay") != std::string::npos || n.find("pre-delay") != std::string::npos) {
      return -1;
    }
    if (n.find("decay") != std::string::npos) {
      return 10;
    }
    if (n.find("size") != std::string::npos) {
      return 6;
    }
    if (n.find("time") != std::string::npos || n.find("length") != std::string::npos) {
      return 4;
    }
    return -1;
  }
  if (want == "drive") {
    if (n.find("drive") != std::string::npos) {
      return 10;
    }
    if (n.find("dist") != std::string::npos) {
      return 8;
    }
    if (n.find("sat") != std::string::npos) {
      return 7;
    }
    if (n == "gain" || n.find("gain") != std::string::npos) {
      return 3;
    }
    return -1;
  }
  if (want == "cutoff") {
    if (n.find("cutoff") != std::string::npos) {
      return 10;
    }
    if (n.find("freq") != std::string::npos) {
      return 6;
    }
    return -1;
  }
  if (want == "feedback") {
    if (n.find("feedback") != std::string::npos || n == "fb") {
      return 10;
    }
    if (n.find("regen") != std::string::npos) {
      return 6;
    }
    return -1;
  }
  return -1;
}

bool param_role_matches(const std::string& param_name, const std::string& role) {
  return param_role_score(param_name, role) > 0;
}

double param_role_target_normalized(const std::string& role, double amount) {
  const double t = std::min(1.0, std::max(0.01, amount));
  const std::string want = ascii_lower(role);
  if (want == "wet") {
    return 0.35 + 0.45 * t;
  }
  if (want == "decay") {
    return 0.40 + 0.40 * t;
  }
  if (want == "drive") {
    return 0.25 + 0.50 * t;
  }
  if (want == "cutoff") {
    return 0.35;
  }
  if (want == "feedback") {
    return 0.30 + 0.50 * t;
  }
  return t;
}

const SoundTrackState* find_sound_track(const std::vector<SoundTrackState>& tracks,
                                        const std::string& id_or_query) {
  if (id_or_query.empty()) {
    return nullptr;
  }
  for (const SoundTrackState& track : tracks) {
    if (track.id == id_or_query) {
      return &track;
    }
  }
  const SoundTrackState* best = nullptr;
  int best_score = 0;
  for (const SoundTrackState& track : tracks) {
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

std::optional<SoundIntent> sound_intent_from_name(const std::string& name) {
  std::string key;
  key.reserve(name.size());
  for (unsigned char c : name) {
    if (std::isalnum(c)) {
      key.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  if (key == "makedreamier" || key == "dreamier" || key == "dreamy") {
    return SoundIntent::MakeDreamier;
  }
  if (key == "movebackward") {
    return SoundIntent::MoveBackward;
  }
  if (key == "increasereverb") {
    return SoundIntent::IncreaseReverb;
  }
  if (key == "increasedistortion") {
    return SoundIntent::IncreaseDistortion;
  }
  if (key == "createtelephoneeffect" || key == "telephone") {
    return SoundIntent::CreateTelephoneEffect;
  }
  if (key == "copyfxchain" || key == "copychain") {
    return SoundIntent::CopyFxChain;
  }
  return std::nullopt;
}

const char* sound_intent_name(SoundIntent intent) {
  switch (intent) {
    case SoundIntent::MakeDreamier:
      return "make_dreamier";
    case SoundIntent::MoveBackward:
      return "move_backward";
    case SoundIntent::IncreaseReverb:
      return "increase_reverb";
    case SoundIntent::IncreaseDistortion:
      return "increase_distortion";
    case SoundIntent::CreateTelephoneEffect:
      return "create_telephone_effect";
    case SoundIntent::CopyFxChain:
      return "copy_fx_chain";
  }
  return "unknown";
}

std::string sound_undo_label(SoundIntent intent) {
  switch (intent) {
    case SoundIntent::MakeDreamier:
      return "AI: Sound dreamier";
    case SoundIntent::MoveBackward:
      return "AI: Sound move backward";
    case SoundIntent::IncreaseReverb:
      return "AI: Sound increase reverb";
    case SoundIntent::IncreaseDistortion:
      return "AI: Sound increase distortion";
    case SoundIntent::CreateTelephoneEffect:
      return "AI: Sound telephone";
    case SoundIntent::CopyFxChain:
      return "AI: Sound copy FX chain";
  }
  return "AI: Sound";
}

std::string validate_sound_spec(const SoundSpec& spec) {
  if (!std::isfinite(spec.amount) || spec.amount < 0.01 || spec.amount > 1.0) {
    return "apply_sound.amount must be between 0.01 and 1.0.";
  }
  if (!spec.plugin.empty() && spec.plugin.size() > 256) {
    return "apply_sound.plugin must be 1-256 characters.";
  }
  if (spec.intent == SoundIntent::CopyFxChain) {
    if (spec.source_track_id.empty() && spec.source.empty()) {
      return "apply_sound requires sourceTrackId or source for copy_fx_chain.";
    }
    if (spec.track_id.empty() && spec.target.empty()) {
      return "apply_sound requires trackId or target for copy_fx_chain.";
    }
    return {};
  }
  if (spec.track_id.empty() && spec.target.empty()) {
    return "apply_sound requires trackId or target.";
  }
  return {};
}

bool compile_sound(const SoundSpec& spec, const std::vector<SoundTrackState>& tracks,
                   const std::vector<PluginDescription>& catalog, SoundPlan* out) {
  if (!out) {
    return false;
  }
  *out = SoundPlan{};
  const std::string spec_error = validate_sound_spec(spec);
  if (!spec_error.empty()) {
    out->error = spec_error;
    return false;
  }

  if (spec.intent == SoundIntent::CopyFxChain) {
    const SoundTrackState* source =
        resolve_required(tracks, spec.source_track_id, spec.source, out, "Source");
    if (!source) {
      return false;
    }
    const SoundTrackState* dest = resolve_required(tracks, spec.track_id, spec.target, out, "Target");
    if (!dest) {
      return false;
    }
    if (source->id == dest->id) {
      out->error = "Source and destination tracks must differ.";
      return false;
    }
    out->source_track_id = source->id;
    out->primary_track_id = dest->id;
    SoundAction action;
    action.kind = SoundActionKind::CopyChain;
    action.track_id = dest->id;
    action.source_track_id = source->id;
    out->actions.push_back(action);
    return true;
  }

  const SoundTrackState* primary = resolve_required(tracks, spec.track_id, spec.target, out, "Target");
  if (!primary) {
    return false;
  }
  out->primary_track_id = primary->id;

  const std::vector<std::string> reverb_caps{"reverb", "space", "ambience"};
  const std::vector<std::string> delay_caps{"delay", "echo"};
  const std::vector<std::string> distortion_caps{"distortion"};
  const std::vector<std::string> eq_caps{"eq", "filtering"};

  switch (spec.intent) {
    case SoundIntent::MakeDreamier: {
      if (!add_capability_fx(out, *primary, catalog, spec.plugin, reverb_caps, "reverb", true,
                             {{"wet", spec.amount}, {"decay", spec.amount}})) {
        return false;
      }
      if (!add_capability_fx(out, *primary, catalog, spec.plugin, delay_caps, "delay", false,
                             {{"wet", std::max(0.01, spec.amount * 0.45)}})) {
        return false;
      }
      auto eq = pick_plugin_by_capability(eq_caps, primary, catalog, spec.plugin);
      if (eq) {
        add_ensure(out, *primary, *eq, "eq");
        if (uses_reaeq(eq->plugin)) {
          SoundEqBand shelf;
          shelf.band_type = 3;
          shelf.band_index = 0;
          shelf.freq_hz = 8000.0;
          shelf.gain_db = -2.5 * spec.amount;
          shelf.q = 0.7;
          shelf.enabled = true;
          add_eq_band(out, *primary, shelf);
        }
      }
      return true;
    }
    case SoundIntent::MoveBackward: {
      SoundAction volume;
      volume.kind = SoundActionKind::SetVolume;
      volume.track_id = primary->id;
      volume.volume = clamp_volume(primary->volume * (1.0 - 0.4 * spec.amount));
      out->actions.push_back(volume);
      return add_capability_fx(out, *primary, catalog, spec.plugin, reverb_caps, "reverb", true,
                               {{"wet", spec.amount}});
    }
    case SoundIntent::IncreaseReverb:
      return add_capability_fx(out, *primary, catalog, spec.plugin, reverb_caps, "reverb", true,
                               {{"wet", spec.amount}, {"decay", spec.amount}});
    case SoundIntent::IncreaseDistortion:
      return add_capability_fx(out, *primary, catalog, spec.plugin, distortion_caps, "distortion", true,
                               {{"drive", spec.amount}});
    case SoundIntent::CreateTelephoneEffect: {
      auto eq = pick_plugin_by_capability(eq_caps, primary, catalog, spec.plugin);
      if (!eq) {
        if (!spec.plugin.empty()) {
          out->error = std::string("No installed plugin matching '") + spec.plugin + "' provides eq.";
        } else {
          out->error = "No installed plugin provides eq.";
        }
        return false;
      }
      add_ensure(out, *primary, *eq, "eq");
      if (uses_reaeq(eq->plugin)) {
        SoundEqBand hipass;
        hipass.band_type = 0;
        hipass.band_index = 0;
        hipass.freq_hz = 400.0;
        hipass.gain_db = 0.0;
        hipass.q = 0.7;
        hipass.enabled = true;
        add_eq_band(out, *primary, hipass);

        SoundEqBand lopass;
        lopass.band_type = 4;
        lopass.band_index = 0;
        lopass.freq_hz = 3400.0;
        lopass.gain_db = 0.0;
        lopass.q = 0.7;
        lopass.enabled = true;
        add_eq_band(out, *primary, lopass);
      } else {
        add_bind(out, *primary, *eq, "eq", "cutoff", spec.amount);
      }
      return true;
    }
    case SoundIntent::CopyFxChain:
      break;
  }
  out->error = "Unknown sound intent.";
  return false;
}

}  // namespace rpos
