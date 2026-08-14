#include "timeline/convert.h"

#include <cmath>

namespace rpos {

namespace {

constexpr double kQnEpsilon = 1e-9;

int positive_or_default(int value, int fallback) {
  return value > 0 ? value : fallback;
}

}  // namespace

double qn_per_beat(int denominator) {
  return 4.0 / static_cast<double>(positive_or_default(denominator, 4));
}

double ticks_per_beat(int denominator) {
  return static_cast<double>(kPpq) * qn_per_beat(denominator);
}

double qn_per_bar(TimeSignature ts) {
  return static_cast<double>(positive_or_default(ts.numerator, 4)) * qn_per_beat(ts.denominator);
}

double beats_to_qn(double beats, int denominator) {
  return beats * qn_per_beat(denominator);
}

double bars_to_qn(double bars, TimeSignature ts) {
  return bars * qn_per_bar(ts);
}

double musical_to_qn(const MusicalPosition& pos, TimeSignature ts) {
  const int bar = pos.bar < 1 ? 1 : pos.bar;
  const int beat = pos.beat < 1 ? 1 : pos.beat;
  const int tick = pos.tick < 0 ? 0 : pos.tick;
  return static_cast<double>(bar - 1) * qn_per_bar(ts) +
         static_cast<double>(beat - 1) * qn_per_beat(ts.denominator) +
         static_cast<double>(tick) / static_cast<double>(kPpq);
}

MusicalPosition qn_to_musical(double qn, TimeSignature ts) {
  if (!std::isfinite(qn) || qn < 0.0) {
    qn = 0.0;
  }

  const double bar_qn = qn_per_bar(ts);
  const double beat_qn = qn_per_beat(ts.denominator);
  const double beat_ticks = ticks_per_beat(ts.denominator);
  const int beats_per_bar = positive_or_default(ts.numerator, 4);

  int bar_index = static_cast<int>(std::floor((qn + kQnEpsilon) / bar_qn));
  if (bar_index < 0) {
    bar_index = 0;
  }
  double qn_in_bar = qn - static_cast<double>(bar_index) * bar_qn;
  if (qn_in_bar < 0.0) {
    qn_in_bar = 0.0;
  }

  int beat_index = static_cast<int>(std::floor((qn_in_bar + kQnEpsilon) / beat_qn));
  if (beat_index < 0) {
    beat_index = 0;
  }
  double qn_in_beat = qn_in_bar - static_cast<double>(beat_index) * beat_qn;
  if (qn_in_beat < 0.0) {
    qn_in_beat = 0.0;
  }

  int tick = static_cast<int>(std::llround(qn_in_beat * static_cast<double>(kPpq)));
  if (beat_ticks > 0.0 && tick >= static_cast<int>(std::llround(beat_ticks))) {
    tick = 0;
    beat_index += 1;
  }
  if (beat_index >= beats_per_bar) {
    beat_index -= beats_per_bar;
    bar_index += 1;
  }

  MusicalPosition pos;
  pos.bar = bar_index + 1;
  pos.beat = beat_index + 1;
  pos.tick = tick;
  return pos;
}

bool musical_positions_equal(const MusicalPosition& a, const MusicalPosition& b) {
  return a.bar == b.bar && a.beat == b.beat && a.tick == b.tick;
}

}  // namespace rpos
