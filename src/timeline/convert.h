#pragma once

namespace rpos {

inline constexpr int kPpq = 960;

struct MusicalPosition {
  int bar = 1;
  int beat = 1;
  int tick = 0;
};

struct TimeSignature {
  int numerator = 4;
  int denominator = 4;
};

double qn_per_beat(int denominator);
double ticks_per_beat(int denominator);
double qn_per_bar(TimeSignature ts);
double beats_to_qn(double beats, int denominator);
double bars_to_qn(double bars, TimeSignature ts);
double musical_to_qn(const MusicalPosition& pos, TimeSignature ts);
MusicalPosition qn_to_musical(double qn, TimeSignature ts);

bool musical_positions_equal(const MusicalPosition& a, const MusicalPosition& b);

}  // namespace rpos
