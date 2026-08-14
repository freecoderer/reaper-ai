#include "production/accompaniment.h"

#include "music/pitch.h"
#include "timeline/convert.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace rpos {
namespace {

constexpr double kQnEps = 1e-6;
constexpr std::size_t kMaxGeneratedNotes = 512;

double used_bpm(const SourceAnalysisResult& analysis) {
  if (analysis.bpm > 1.0) {
    return analysis.bpm;
  }
  if (analysis.project_bpm > 1.0) {
    return analysis.project_bpm;
  }
  return 120.0;
}

double seconds_to_rel_qn(double seconds, const SourceAnalysisResult& analysis) {
  return (seconds - analysis.start_seconds) * used_bpm(analysis) / 60.0;
}

double total_qn_of(const SourceAnalysisResult& analysis) {
  const double qn = analysis.length_seconds * used_bpm(analysis) / 60.0;
  return qn > 0.25 ? qn : 0.25;
}

TimeSignature analysis_time_signature(const SourceAnalysisResult& analysis) {
  TimeSignature ts;
  ts.numerator = analysis.numerator > 0 ? analysis.numerator : 4;
  ts.denominator = analysis.denominator > 0 ? analysis.denominator : 4;
  return ts;
}

int beat_in_bar(double start_qn, TimeSignature ts) {
  const double bar_qn = qn_per_bar(ts);
  const double beat_qn = qn_per_beat(ts.denominator);
  if (bar_qn <= kQnEps || beat_qn <= kQnEps) {
    return 1;
  }
  double qn_in_bar = std::fmod(start_qn, bar_qn);
  if (qn_in_bar < 0.0) {
    qn_in_bar += bar_qn;
  }
  int beat = static_cast<int>(std::floor((qn_in_bar + kQnEps) / beat_qn)) + 1;
  if (beat < 1) {
    beat = 1;
  }
  if (beat > ts.numerator) {
    beat = ts.numerator;
  }
  return beat;
}

double nearest_dynamics(const SourceAnalysisResult& analysis, double seconds, double fallback) {
  if (analysis.dynamics.empty()) {
    return fallback;
  }
  double best = analysis.dynamics.front().value;
  double best_dt = std::fabs(analysis.dynamics.front().seconds - seconds);
  for (const AnalysisDynamicsPoint& point : analysis.dynamics) {
    const double dt = std::fabs(point.seconds - seconds);
    if (dt < best_dt) {
      best_dt = dt;
      best = point.value;
    }
  }
  return std::clamp(best, 0.0, 1.0);
}

int velocity_from(double strength, int lo, int hi) {
  strength = std::clamp(strength, 0.0, 1.0);
  if (hi < lo) {
    std::swap(lo, hi);
  }
  return lo + static_cast<int>(std::llround(strength * static_cast<double>(hi - lo)));
}

int lowest_pitch_near(const SourceAnalysisResult& analysis, double seconds) {
  int lowest = -1;
  for (const MidiSourceEvent& note : analysis.notes) {
    if (std::fabs(note.start_seconds - seconds) <= 0.02) {
      if (lowest < 0 || note.pitch < lowest) {
        lowest = note.pitch;
      }
    }
  }
  return lowest;
}

std::vector<double> beat_times_or_grid(const SourceAnalysisResult& analysis) {
  if (!analysis.beat_seconds.empty()) {
    return analysis.beat_seconds;
  }
  std::vector<double> beats;
  const double beat_dur = 60.0 / used_bpm(analysis);
  const double end = analysis.start_seconds + analysis.length_seconds;
  for (double t = analysis.start_seconds; t < end - 1e-4; t += beat_dur) {
    beats.push_back(t);
  }
  if (beats.empty()) {
    beats.push_back(analysis.start_seconds);
  }
  return beats;
}

double hat_step_qn(const SourceAnalysisResult& analysis, double density) {
  const double source_density = analysis.groove.density_per_bar;
  if (density <= 0.3 || source_density < 1.5) {
    return 1.0;
  }
  if (density >= 0.75 || source_density >= 8.0) {
    return 0.25;
  }
  return 0.5;
}

void add_drum_note(std::vector<Note>* notes, std::set<std::pair<int, int>>* used, int pitch, double start_qn,
                   double length_qn, int velocity, double total_qn) {
  if (!notes || !used || total_qn <= kQnEps) {
    return;
  }
  constexpr double kGrid = 0.25;
  double snapped = std::round(start_qn / kGrid) * kGrid;
  if (snapped < 0.0) {
    snapped = 0.0;
  }
  if (snapped >= total_qn - kQnEps) {
    return;
  }
  if (notes->size() >= kMaxGeneratedNotes) {
    return;
  }
  const int key = static_cast<int>(std::llround(snapped / kGrid));
  if (!used->insert({pitch, key}).second) {
    return;
  }
  Note note;
  note.pitch = pitch;
  note.velocity = std::clamp(velocity, 1, 127);
  note.channel = kGmDrumChannel;
  note.start_qn = snapped;
  note.length_qn = length_qn;
  if (note.length_qn < 0.08) {
    note.length_qn = 0.08;
  }
  if (note.start_qn + note.length_qn > total_qn) {
    note.length_qn = total_qn - note.start_qn;
  }
  if (note.length_qn <= kQnEps) {
    return;
  }
  notes->push_back(note);
}

AccompanimentPart generate_drums(const SourceAnalysisResult& analysis, const AccompanimentSpec& spec) {
  AccompanimentPart part;
  part.role = "drums";
  part.track_name = default_track_name_for_role("drums");

  const double total_qn = total_qn_of(analysis);
  const TimeSignature ts = analysis_time_signature(analysis);
  const double density = spec.density;
  std::set<std::pair<int, int>> used;

  const std::vector<double> beats = beat_times_or_grid(analysis);
  for (double seconds : beats) {
    const double qn = seconds_to_rel_qn(seconds, analysis);
    if (qn < -kQnEps || qn >= total_qn - kQnEps) {
      continue;
    }
    const int beat = beat_in_bar(qn, ts);
    const double strength = nearest_dynamics(analysis, seconds, 0.7);
    if (beat == 1) {
      add_drum_note(&part.notes, &used, kGmKick, qn, 0.25, velocity_from(std::max(strength, 0.75), 96, 127),
                    total_qn);
    } else if (ts.numerator >= 4 && beat == 3 && density >= 0.4) {
      add_drum_note(&part.notes, &used, kGmKick, qn, 0.25, velocity_from(strength, 72, 110), total_qn);
    }
    if ((beat == 2 || (ts.numerator >= 4 && beat == 4) || (ts.numerator == 3 && beat == 3)) && density >= 0.25) {
      add_drum_note(&part.notes, &used, kGmSnare, qn, 0.25, velocity_from(std::max(strength, 0.6), 84, 120),
                    total_qn);
    }
  }

  for (const AnalysisOnset& onset : analysis.onsets) {
    const double qn = seconds_to_rel_qn(onset.seconds, analysis);
    if (qn < -kQnEps || qn >= total_qn - kQnEps) {
      continue;
    }
    const int beat = beat_in_bar(qn, ts);
    const int pitch = lowest_pitch_near(analysis, onset.seconds);
    const bool low = pitch >= 0 && pitch < 50;
    const bool high = pitch > 75;
    if (high) {
      continue;
    }
    if (low || beat == 1 || beat == 3 || onset.strength >= 0.72) {
      add_drum_note(&part.notes, &used, kGmKick, qn, 0.25, velocity_from(onset.strength, 88, 127), total_qn);
    } else if (density >= 0.35) {
      add_drum_note(&part.notes, &used, kGmSnare, qn, 0.25, velocity_from(onset.strength, 80, 118), total_qn);
    }
  }

  const double hat_step = hat_step_qn(analysis, density);
  for (double qn = 0.0; qn < total_qn - kQnEps; qn += hat_step) {
    const double seconds = analysis.start_seconds + qn * 60.0 / used_bpm(analysis);
    double strength = nearest_dynamics(analysis, seconds, 0.45);
    if (beat_in_bar(qn, ts) == 1) {
      strength = std::min(1.0, strength + 0.12);
    }
    add_drum_note(&part.notes, &used, kGmClosedHat, qn, hat_step * 0.8, velocity_from(strength, 48, 96), total_qn);
  }

  std::sort(part.notes.begin(), part.notes.end(), [](const Note& a, const Note& b) {
    if (a.start_qn != b.start_qn) {
      return a.start_qn < b.start_qn;
    }
    return a.pitch < b.pitch;
  });
  return part;
}

std::vector<AnalysisChordEvent> chords_or_fallback(const SourceAnalysisResult& analysis) {
  if (!analysis.harmony.chords.empty()) {
    return analysis.harmony.chords;
  }
  AnalysisChordEvent chord;
  chord.start_seconds = analysis.start_seconds;
  chord.length_seconds = analysis.length_seconds > 0.0 ? analysis.length_seconds : 1.0;
  chord.root_pc = analysis.harmony.key_pc;
  chord.root_name = analysis.harmony.key_root.empty() ? "C" : analysis.harmony.key_root;
  chord.quality = analysis.harmony.mode == "minor" ? "minor" : "major";
  chord.symbol = chord.root_name;
  chord.confidence = analysis.harmony.key_confidence;
  return {chord};
}

int bass_pitch_for_pc(int pc, int previous) {
  int best = midi_from_pitch_class(pc, 2);
  best = std::clamp(best, kBassMinPitch, kBassMaxPitch);
  if (previous < 0) {
    return best;
  }
  for (int octave = 1; octave <= 3; ++octave) {
    const int candidate = midi_from_pitch_class(pc, octave);
    if (candidate < kBassMinPitch || candidate > kBassMaxPitch) {
      continue;
    }
    if (std::abs(candidate - previous) < std::abs(best - previous)) {
      best = candidate;
    }
  }
  return best;
}

bool source_covers_bass_register(const SourceAnalysisResult& analysis, double seconds) {
  for (const MidiSourceEvent& note : analysis.notes) {
    if (note.pitch < kBassMinPitch || note.pitch > 47) {
      continue;
    }
    const double end = note.start_seconds + std::max(note.length_seconds, 0.05);
    if (note.start_seconds <= seconds + 0.03 && end > seconds) {
      return true;
    }
  }
  return false;
}

void add_bass_note(std::vector<Note>* notes, std::set<int>* used_keys, int pitch, double start_qn,
                   double length_qn, int velocity, double total_qn) {
  if (!notes || !used_keys || total_qn <= kQnEps) {
    return;
  }
  constexpr double kGrid = 0.5;
  double snapped = std::round(start_qn / kGrid) * kGrid;
  if (snapped < 0.0) {
    snapped = 0.0;
  }
  if (snapped >= total_qn - kQnEps) {
    return;
  }
  if (notes->size() >= kMaxGeneratedNotes) {
    return;
  }
  const int key = static_cast<int>(std::llround(snapped / kGrid));
  if (!used_keys->insert(key).second) {
    return;
  }
  Note note;
  note.pitch = std::clamp(pitch, kBassMinPitch, kBassMaxPitch);
  note.velocity = std::clamp(velocity, 1, 127);
  note.channel = kBassChannel;
  note.start_qn = snapped;
  note.length_qn = length_qn;
  if (note.length_qn < 0.25) {
    note.length_qn = 0.25;
  }
  if (note.start_qn + note.length_qn > total_qn) {
    note.length_qn = total_qn - note.start_qn;
  }
  if (note.length_qn <= kQnEps) {
    used_keys->erase(key);
    return;
  }
  notes->push_back(note);
}

AccompanimentPart generate_bass(const SourceAnalysisResult& analysis, const AccompanimentSpec& spec,
                                const std::vector<Note>* drum_notes) {
  AccompanimentPart part;
  part.role = "bass";
  part.track_name = default_track_name_for_role("bass");

  const double total_qn = total_qn_of(analysis);
  const TimeSignature ts = analysis_time_signature(analysis);
  const double density = spec.density;
  const double min_gap_qn = density <= 0.35 ? 2.0 : density >= 0.75 ? 0.5 : 1.0;
  std::set<int> used;
  int previous_pitch = -1;
  double last_qn = -1e9;

  auto place = [&](double start_qn, int root_pc, double length_qn, int velocity, bool force) {
    if (!force && start_qn - last_qn < min_gap_qn - kQnEps) {
      return;
    }
    const double seconds = analysis.start_seconds + start_qn * 60.0 / used_bpm(analysis);
    if (!force && source_covers_bass_register(analysis, seconds)) {
      return;
    }
    const int pitch = bass_pitch_for_pc(root_pc, previous_pitch);
    const std::size_t before = part.notes.size();
    add_bass_note(&part.notes, &used, pitch, start_qn, length_qn, velocity, total_qn);
    if (part.notes.size() > before) {
      previous_pitch = part.notes.back().pitch;
      last_qn = part.notes.back().start_qn;
    }
  };

  const std::vector<AnalysisChordEvent> chords = chords_or_fallback(analysis);
  for (const AnalysisChordEvent& chord : chords) {
    const double start_qn = seconds_to_rel_qn(chord.start_seconds, analysis);
    const double length_qn = std::max(chord.length_seconds * used_bpm(analysis) / 60.0, 0.5);
    if (start_qn >= total_qn - kQnEps) {
      continue;
    }
    const double strength = nearest_dynamics(analysis, chord.start_seconds, 0.7);
    place(start_qn, chord.root_pc, std::min(length_qn * 0.85, 2.0), velocity_from(std::max(strength, 0.65), 84, 118),
          true);
    if (density >= 0.5 && length_qn >= 1.75) {
      const double mid_qn = start_qn + (ts.numerator >= 4 ? qn_per_beat(ts.denominator) * 2.0 : length_qn * 0.5);
      if (mid_qn < start_qn + length_qn - 0.25 && mid_qn < total_qn) {
        place(mid_qn, chord.root_pc, 0.75, velocity_from(strength, 70, 100), false);
      }
    }
  }

  std::vector<double> lock_qns;
  if (drum_notes) {
    for (const Note& note : *drum_notes) {
      if (note.pitch == kGmKick) {
        lock_qns.push_back(note.start_qn);
      }
    }
  } else {
    for (double seconds : beat_times_or_grid(analysis)) {
      const double qn = seconds_to_rel_qn(seconds, analysis);
      if (beat_in_bar(qn, ts) == 1) {
        lock_qns.push_back(qn);
      }
    }
  }
  for (double qn : lock_qns) {
    if (qn < -kQnEps || qn >= total_qn - kQnEps) {
      continue;
    }
    int root_pc = analysis.harmony.key_pc;
    for (const AnalysisChordEvent& chord : chords) {
      const double chord_start = seconds_to_rel_qn(chord.start_seconds, analysis);
      const double chord_end = chord_start + std::max(chord.length_seconds * used_bpm(analysis) / 60.0, 0.25);
      if (qn + kQnEps >= chord_start && qn < chord_end) {
        root_pc = chord.root_pc;
        break;
      }
    }
    const int beat = beat_in_bar(qn, ts);
    if (beat == 1 || (ts.numerator >= 4 && beat == 3 && density >= 0.45)) {
      const double seconds = analysis.start_seconds + qn * 60.0 / used_bpm(analysis);
      place(qn, root_pc, 0.85, velocity_from(nearest_dynamics(analysis, seconds, 0.6), 72, 108), false);
    }
  }

  if (part.notes.empty() && !chords.empty()) {
    const AnalysisChordEvent& chord = chords.front();
    place(0.0, chord.root_pc, std::min(total_qn, 2.0), 96, true);
  }

  std::sort(part.notes.begin(), part.notes.end(), [](const Note& a, const Note& b) {
    if (a.start_qn != b.start_qn) {
      return a.start_qn < b.start_qn;
    }
    return a.pitch < b.pitch;
  });
  return part;
}

}  // namespace

std::string normalize_accompaniment_role(const std::string& role) {
  std::string value = ascii_lower(trim_copy(role));
  if (value == "drum" || value == "percussion") {
    return "drums";
  }
  return value;
}

bool accompaniment_role_supported(const std::string& role) {
  const std::string normalized = normalize_accompaniment_role(role);
  return normalized == "drums" || normalized == "bass";
}

std::string default_track_name_for_role(const std::string& role) {
  const std::string normalized = normalize_accompaniment_role(role);
  if (normalized == "drums") {
    return "Drums";
  }
  if (normalized == "bass") {
    return "Bass";
  }
  if (normalized.empty()) {
    return "AI Part";
  }
  std::string name = normalized;
  name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
  return name;
}

std::string validate_accompaniment_spec(const AccompanimentSpec& spec) {
  if (spec.roles.empty() || spec.roles.size() > 8) {
    return "create_accompaniment.roles must contain 1-8 role names.";
  }
  if (!std::isfinite(spec.density) || spec.density < 0.0 || spec.density > 1.0) {
    return "create_accompaniment.density must be between 0.0 and 1.0.";
  }
  if (!spec.track_name.empty()) {
    if (spec.track_name.size() > 256 || spec.track_name.find('\0') != std::string::npos) {
      return "create_accompaniment.trackName must be 1-256 characters without NUL.";
    }
  }
  std::set<std::string> seen;
  for (std::size_t i = 0; i < spec.roles.size(); ++i) {
    const std::string normalized = normalize_accompaniment_role(spec.roles[i]);
    if (normalized.empty() || spec.roles[i].size() > 32) {
      return "create_accompaniment.roles[" + std::to_string(i) + "] must be a role name.";
    }
    if (!seen.insert(normalized).second) {
      continue;
    }
    if (normalized == "keys" || normalized == "harmony" || normalized == "melody") {
      return "create_accompaniment role '" + normalized + "' is not implemented yet.";
    }
    if (!accompaniment_role_supported(normalized)) {
      return "create_accompaniment.roles[" + std::to_string(i) + "] is not a known role.";
    }
  }
  if (seen.empty()) {
    return "create_accompaniment.roles must contain 1-8 role names.";
  }
  return {};
}

bool compile_accompaniment(const SourceAnalysisResult& analysis, const AccompanimentSpec& spec,
                           AccompanimentResult* out) {
  AccompanimentResult result;
  const std::string error = validate_accompaniment_spec(spec);
  if (!error.empty()) {
    result.error = error;
    if (out) {
      *out = std::move(result);
    }
    return false;
  }
  if (analysis.length_seconds <= 0.0 && analysis.onsets.empty() && analysis.beat_seconds.empty()) {
    result.error = "create_accompaniment needs a source with a usable duration.";
    if (out) {
      *out = std::move(result);
    }
    return false;
  }

  std::vector<std::string> unique_roles;
  std::set<std::string> seen;
  for (const std::string& role : spec.roles) {
    const std::string normalized = normalize_accompaniment_role(role);
    if (seen.insert(normalized).second) {
      unique_roles.push_back(normalized);
    }
  }

  AccompanimentPart drums_part;
  AccompanimentPart bass_part;
  bool have_drums = false;
  bool have_bass = false;
  for (const std::string& role : unique_roles) {
    if (role == "drums") {
      drums_part = generate_drums(analysis, spec);
      have_drums = true;
    }
  }
  for (const std::string& role : unique_roles) {
    if (role == "bass") {
      bass_part = generate_bass(analysis, spec, have_drums ? &drums_part.notes : nullptr);
      have_bass = true;
    }
  }
  for (const std::string& role : unique_roles) {
    if (role == "drums" && have_drums) {
      result.parts.push_back(drums_part);
    } else if (role == "bass" && have_bass) {
      result.parts.push_back(bass_part);
    }
  }
  if (!spec.track_name.empty() && result.parts.size() == 1) {
    result.parts.front().track_name = spec.track_name;
  }

  bool missing_notes = result.parts.empty();
  for (const AccompanimentPart& part : result.parts) {
    if (part.notes.empty()) {
      missing_notes = true;
    }
  }
  if (missing_notes) {
    result.error = "create_accompaniment did not generate any notes.";
    if (out) {
      *out = std::move(result);
    }
    return false;
  }

  const TimeSignature ts = analysis_time_signature(analysis);
  const double bars = qn_per_bar(ts) > 0.0 ? total_qn_of(analysis) / qn_per_bar(ts) : 0.0;
  result.phrase.start = {1, 1, 0};
  result.phrase.length_bars = bars;
  result.phrase.motif = "source_fit";
  for (const std::string& role : unique_roles) {
    result.phrase.motif += "_" + role;
  }
  result.phrase.energy = std::clamp(analysis.groove.density_per_bar / 8.0, 0.2, 1.0);
  result.phrase.variation_source = analysis.source_kind;

  result.section.type = "custom";
  result.section.start = {1, 1, 0};
  result.section.length_bars = bars;
  result.section.energy = result.phrase.energy;
  result.section.instrumentation = unique_roles;
  for (const AnalysisChordEvent& chord : analysis.harmony.chords) {
    if (result.section.harmony.empty() || result.section.harmony.back() != chord.symbol) {
      result.section.harmony.push_back(chord.symbol);
    }
  }

  if (out) {
    *out = std::move(result);
  }
  return true;
}

}  // namespace rpos
