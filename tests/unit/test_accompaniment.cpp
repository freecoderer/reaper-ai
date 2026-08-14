#include "analysis/types.h"
#include "production/accompaniment.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1;                                                            \
    }                                                                      \
  } while (0)

namespace {

bool close(double actual, double expected, double tol) {
  return std::fabs(actual - expected) <= tol;
}

int count_pitch(const std::vector<rpos::Note>& notes, int pitch) {
  int count = 0;
  for (const rpos::Note& note : notes) {
    if (note.pitch == pitch) {
      ++count;
    }
  }
  return count;
}

bool has_note_near(const std::vector<rpos::Note>& notes, double qn, double tol) {
  for (const rpos::Note& note : notes) {
    if (std::fabs(note.start_qn - qn) <= tol) {
      return true;
    }
  }
  return false;
}

rpos::SourceAnalysisResult midi_stabs() {
  rpos::AnalysisContext ctx;
  ctx.start_seconds = 0.0;
  ctx.length_seconds = 8.0;
  ctx.project_bpm = 120.0;
  ctx.numerator = 4;
  ctx.denominator = 4;
  std::vector<rpos::MidiSourceEvent> notes = {
      {0.0, 0.4, 36, 110},
      {0.5, 0.4, 60, 90},
      {1.0, 0.4, 40, 100},
      {1.5, 0.4, 62, 80},
  };
  return rpos::analyze_midi_source(notes, ctx);
}

}  // namespace

int main() {
  CHECK(rpos::normalize_accompaniment_role("Drum") == "drums");
  CHECK(rpos::normalize_accompaniment_role("percussion") == "drums");
  CHECK(rpos::accompaniment_role_supported("drums"));
  CHECK(rpos::accompaniment_role_supported("bass"));
  CHECK(!rpos::accompaniment_role_supported("keys"));
  CHECK(rpos::default_track_name_for_role("drums") == "Drums");
  CHECK(rpos::default_track_name_for_role("bass") == "Bass");

  {
    rpos::AccompanimentSpec spec;
    spec.roles = {"keys"};
    CHECK(!rpos::validate_accompaniment_spec(spec).empty());
  }

  {
    rpos::AccompanimentSpec spec;
    spec.roles = {};
    CHECK(!rpos::validate_accompaniment_spec(spec).empty());
  }

  {
    rpos::AccompanimentSpec spec;
    spec.roles = {"drums"};
    spec.density = 1.5;
    CHECK(!rpos::validate_accompaniment_spec(spec).empty());
  }

  const rpos::SourceAnalysisResult analysis = midi_stabs();
  CHECK(analysis.onsets.size() == 4);

  {
    rpos::AccompanimentSpec spec;
    spec.roles = {"drums"};
    rpos::AccompanimentResult result;
    CHECK(rpos::compile_accompaniment(analysis, spec, &result));
    CHECK(result.parts.size() == 1);
    CHECK(result.parts[0].role == "drums");
    CHECK(result.parts[0].track_name == "Drums");
    const std::vector<rpos::Note>& notes = result.parts[0].notes;
    CHECK(!notes.empty());
    CHECK(count_pitch(notes, rpos::kGmKick) >= 2);
    CHECK(count_pitch(notes, rpos::kGmSnare) >= 2);
    CHECK(count_pitch(notes, rpos::kGmClosedHat) >= 8);
    CHECK(notes.front().channel == rpos::kGmDrumChannel);
    CHECK(has_note_near(notes, 0.0, 0.26));
    CHECK(has_note_near(notes, 1.0, 0.26));
    CHECK(has_note_near(notes, 2.0, 0.26));
    CHECK(has_note_near(notes, 3.0, 0.26));
    for (const rpos::Note& note : notes) {
      CHECK(note.start_qn >= -1e-9);
      CHECK(note.start_qn + note.length_qn <= 16.0 + 1e-6);
      CHECK(note.pitch == rpos::kGmKick || note.pitch == rpos::kGmSnare || note.pitch == rpos::kGmClosedHat);
    }
    CHECK(result.section.instrumentation.size() == 1);
    CHECK(result.section.instrumentation[0] == "drums");
  }

  {
    rpos::AccompanimentSpec sparse;
    sparse.roles = {"drums"};
    sparse.density = 0.2;
    rpos::AccompanimentSpec dense;
    dense.roles = {"drums"};
    dense.density = 0.9;
    rpos::AccompanimentResult sparse_result;
    rpos::AccompanimentResult dense_result;
    CHECK(rpos::compile_accompaniment(analysis, sparse, &sparse_result));
    CHECK(rpos::compile_accompaniment(analysis, dense, &dense_result));
    CHECK(dense_result.parts[0].notes.size() > sparse_result.parts[0].notes.size());
  }

  {
    rpos::AnalysisContext ctx;
    ctx.start_seconds = 0.0;
    ctx.length_seconds = 4.0;
    ctx.project_bpm = 120.0;
    ctx.numerator = 4;
    ctx.denominator = 4;
    std::vector<rpos::MidiSourceEvent> chords = {
        {0.0, 1.9, 48, 96}, {0.0, 1.9, 52, 90}, {0.0, 1.9, 55, 90},
        {2.0, 1.9, 55, 96}, {2.0, 1.9, 59, 90}, {2.0, 1.9, 62, 90},
    };
    const rpos::SourceAnalysisResult harmony = rpos::analyze_midi_source(chords, ctx);
    CHECK(harmony.harmony.chords.size() >= 2);

    rpos::AccompanimentSpec bass_spec;
    bass_spec.roles = {"bass"};
    rpos::AccompanimentResult bass;
    CHECK(rpos::compile_accompaniment(harmony, bass_spec, &bass));
    CHECK(bass.parts.size() == 1);
    CHECK(bass.parts[0].role == "bass");
    CHECK(bass.parts[0].track_name == "Bass");
    const std::vector<rpos::Note>& notes = bass.parts[0].notes;
    CHECK(!notes.empty());
    CHECK(notes.front().channel == rpos::kBassChannel);
    bool has_c = false;
    bool has_g = false;
    for (const rpos::Note& note : notes) {
      CHECK(note.pitch >= rpos::kBassMinPitch);
      CHECK(note.pitch <= rpos::kBassMaxPitch);
      CHECK(note.channel == rpos::kBassChannel);
      if (note.pitch % 12 == 0 && note.start_qn < 2.0) {
        has_c = true;
      }
      if (note.pitch % 12 == 7 && note.start_qn >= 3.0) {
        has_g = true;
      }
    }
    CHECK(has_c);
    CHECK(has_g);

    rpos::AccompanimentSpec both;
    both.roles = {"drums", "bass"};
    rpos::AccompanimentResult mixed;
    CHECK(rpos::compile_accompaniment(harmony, both, &mixed));
    CHECK(mixed.parts.size() == 2);
    CHECK(mixed.parts[0].role == "drums");
    CHECK(mixed.parts[1].role == "bass");
    CHECK(!mixed.parts[0].notes.empty());
    CHECK(!mixed.parts[1].notes.empty());
    CHECK(mixed.section.instrumentation.size() == 2);
  }

  {
    rpos::AccompanimentSpec spec;
    spec.roles = {"drums", "drum"};
    rpos::AccompanimentResult result;
    CHECK(rpos::compile_accompaniment(analysis, spec, &result));
    CHECK(result.parts.size() == 1);
  }

  CHECK(close(analysis.bpm, 120.0, 1e-9));
  std::printf("accompaniment_tests: ok\n");
  return 0;
}
