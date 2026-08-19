#include "production/mastering.h"

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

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

rpos::MixAnalysis make_analysis(double lufs, double true_peak_db, double crest_db, double rms_db) {
  rpos::MixAnalysis a;
  a.ok = true;
  a.silent = false;
  a.integrated_lufs = lufs;
  a.short_term_lufs = lufs;
  a.true_peak_db = true_peak_db;
  a.sample_peak_db = true_peak_db - 0.3;
  a.crest_db = crest_db;
  a.rms_db = rms_db;
  a.loudness_range_lu = 5.0;
  return a;
}

const rpos::MasterAction* find_kind(const rpos::MasterPlan& plan, rpos::MasterActionKind kind) {
  for (const rpos::MasterAction& action : plan.actions) {
    if (action.kind == kind) {
      return &action;
    }
  }
  return nullptr;
}

int count_fx(const rpos::MasterPlan& plan, const char* name) {
  int n = 0;
  for (const rpos::MasterAction& action : plan.actions) {
    if (action.kind == rpos::MasterActionKind::EnsureFx && action.fx_name == name) {
      ++n;
    }
  }
  return n;
}

}  // namespace

int main() {
  CHECK(rpos::master_intent_from_name("").has_value());
  CHECK(*rpos::master_intent_from_name("") == rpos::MasterIntent::Streaming);
  CHECK(*rpos::master_intent_from_name("streaming") == rpos::MasterIntent::Streaming);
  CHECK(*rpos::master_intent_from_name("KeepDynamic") == rpos::MasterIntent::Dynamic);
  CHECK(*rpos::master_intent_from_name("loud") == rpos::MasterIntent::Loud);
  CHECK(!rpos::master_intent_from_name("jazz"));
  CHECK(std::string(rpos::master_intent_name(rpos::MasterIntent::Streaming)) == "streaming");

  const rpos::MixAnalysis quiet = make_analysis(-22.0, -6.0, 14.0, -28.0);
  rpos::MasterPlan plan;
  CHECK(rpos::compile_master(quiet, rpos::MasterIntent::Streaming, 1.0, std::nullopt, &plan));
  CHECK(plan.ok);
  CHECK(plan.targets.keep_dynamic);
  CHECK(close(plan.targets.integrated_lufs, -14.0, 1e-9));
  CHECK(close(plan.gain_db, 8.0, 1e-6));
  CHECK(find_kind(plan, rpos::MasterActionKind::SetMasterVolume) != nullptr);
  CHECK(count_fx(plan, "ReaLimit") == 1);
  CHECK(count_fx(plan, "ReaComp") == 0);

  rpos::MixAnalysis after = make_analysis(-14.4, -1.2, 12.5, -20.0);
  rpos::MasterVerification passed = rpos::verify_master(quiet, after, plan);
  CHECK(passed.ok);
  CHECK(passed.intent_passed);

  rpos::MixAnalysis crushed = make_analysis(-9.0, -1.0, 3.0, -12.0);
  rpos::MasterVerification failed = rpos::verify_master(quiet, crushed, plan);
  CHECK(failed.ok);
  CHECK(!failed.intent_passed);

  rpos::MasterPlan loud;
  CHECK(rpos::compile_master(quiet, rpos::MasterIntent::Loud, 1.0, false, &loud));
  CHECK(!loud.targets.keep_dynamic);
  CHECK(close(loud.targets.integrated_lufs, -9.0, 1e-9));
  CHECK(loud.gain_db > 8.0);
  CHECK(count_fx(loud, "ReaComp") == 1);
  CHECK(count_fx(loud, "ReaLimit") == 1);

  const rpos::MixAnalysis already = make_analysis(-14.1, -0.4, 11.0, -20.0);
  rpos::MasterPlan safety;
  CHECK(rpos::compile_master(already, rpos::MasterIntent::Streaming, 1.0, true, &safety));
  CHECK(close(safety.gain_db, 0.0, 1e-9));
  CHECK(find_kind(safety, rpos::MasterActionKind::SetMasterVolume) == nullptr);
  CHECK(count_fx(safety, "ReaLimit") == 1);

  rpos::MixAnalysis silent;
  silent.ok = false;
  silent.silent = true;
  silent.error = "silent";
  rpos::MasterPlan bad;
  CHECK(!rpos::compile_master(silent, rpos::MasterIntent::Streaming, 1.0, std::nullopt, &bad));
  CHECK(!bad.ok);

  std::printf("mastering_tests: ok\n");
  return 0;
}
