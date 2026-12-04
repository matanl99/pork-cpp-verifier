// pork-args: --silver
// NaN och ±inf in i <cmath>-kontrakten (granskning av kontrakten 2026-12-04,
// KT1, KT2, KT5): ett eget kontrakt lovar inget ändligt värde.
#include <algorithm>
#include <cmath>
#include <pork/annotations.hpp>

[[clang::annotate("pork::trusted")]] double read_sensor();

// KT1: ceil(NaN) = NaN; vägen klipps inte av.
// rules: SLV-21
// expect: stone: not silver: division by zero
int mixed_ceil() {
  double x = read_sensor();
  double c = std::ceil(x);
  return 10 / (std::isnan(c) ? 0 : 1);
}
// rules: SLV-21
// expect: stone: not silver: division by zero
int mixed_round() {
  double x = read_sensor();
  double c = std::round(x);
  return 10 / (std::isinf(c) ? 0 : 1);
}

// KT2: sqrt(+inf) = +inf.
// rules: SLV-21
// expect: stone: not silver: division by zero
int sqrt_of_inf() {
  double x = read_sensor();
  if (!std::isinf(x) || x < 0.0) return 0;
  double r = std::sqrt(x);
  return 10 / (std::isinf(r) ? 0 : 1);
}

// KT5: NaN som gräns är odefinierat.
// rules: SLV-21
// expect: stone: not silver: precondition of 'std::clamp': no NaN
double clamp_nan_bound(double v) {
  double lo = read_sensor();
  if (!std::isnan(lo)) return 0.0;
  return std::clamp(v, lo, 1.0);
}

// Ändliga värden bevisas som förut.
// rules: SLV-21
// expect: silver: assuming std::ceil
int finite_ceil(double x) {
  PORK_PRE(x >= 0.0 && x <= 3.0);
  const int t[4] = {0, 1, 2, 3};
  return t[static_cast<int>(std::ceil(x))];
}
