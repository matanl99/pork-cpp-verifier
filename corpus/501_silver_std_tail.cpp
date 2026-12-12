// pork-args: --silver
//
// SLV-43: std::cyl_bessel_j throws std::domain_error for nu < 0 or
// x < 0 (libstdc++), which the proof shows cannot happen; reaching
// std::unreachable is undefined, which the proof shows cannot happen either.
// std-trust: builtin
#include <cmath>
#include <utility>

// rules: SLV-43
// expect: stone: not silver: std::cyl_bessel_j throws std::domain_error
double wave_at(double where) { return std::cyl_bessel_j(1.0, where); }

// rules: SLV-43
// expect: silver: assuming std::cyl_bessel_j
double wave_at_checked(double where) {
  if (!(where >= 0.0)) return 0.0;
  return std::cyl_bessel_j(1.0, where);
}

// rules: SLV-43
// expect: silver: assuming std::cyl_bessel_jf
float wave_at_float(float where) { return where < 0.0f ? 0.0f : std::cyl_bessel_jf(2.0f, where); }

// rules: SLV-43
// expect: stone: not silver: std::unreachable may be reached
int clamp_sign(int n) {
  if (n >= 0) return n > 0 ? 1 : 0;
  if (n > -10) return -1;
  std::unreachable();
}

// rules: SLV-43
// expect: silver: assuming std::unreachable
int sign_of(int reading) {
  if (reading > 0) return 1;
  if (reading == 0) return 0;
  if (reading < 0) return -1;
  std::unreachable();
}
