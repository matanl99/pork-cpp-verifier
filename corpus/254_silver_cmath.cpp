// SLV-69: kontrakt för floor, trunc, round (relationer, som ceil) och isfinite,
// isnan, isinf (exakta) i contracts/std.c. Kontrakten prövas mot libm i
// tests/unit/MathContractsTest.cpp.
// pork-args: --silver
#include <cmath>
#include <pork/annotations.hpp>

// rules: SLV-69
// expect: silver: assuming
int bucket(double x) {
  PORK_PRE(x >= 0.0 && x < 10.0);
  const int table[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  return table[static_cast<int>(std::floor(x))];
}

// x == 10 ger index 10.
// rules: SLV-69
// expect: stone: not silver: array index out of bounds
// expect[esbmc]: stone: not silver: array bounds violated
int bucket_closed(double x) {
  PORK_PRE(x >= 0.0 && x <= 10.0);
  const int table[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  return table[static_cast<int>(std::floor(x))];
}

// rules: SLV-69
// expect: silver: assuming
double toward_zero(double x) {
  PORK_PRE(x >= -100.0 && x <= 100.0);
  PORK_POST(double r, r >= -100.0 && r <= 100.0 && (x >= 0.0 ? r >= 0.0 : r <= 0.0));
  return std::trunc(x);
}

// rules: SLV-69
// expect: silver: assuming
float nearest(float x) {
  PORK_PRE(x >= -1000.0f && x <= 1000.0f);
  PORK_POST(float r, r - x <= 0.5f && x - r <= 0.5f);
  return std::round(x);
}

// round kan ge x + 0.5: inte strikt mindre.
// rules: SLV-69
// expect: stone: not silver: postcondition
float nearest_strict(float x) {
  PORK_PRE(x >= -1000.0f && x <= 1000.0f);
  PORK_POST(float r, r - x < 0.5f);
  return std::round(x);
}

// Testramens flyttal är ändliga: isfinite är sann, isnan och isinf falska.
// rules: SLV-69
// expect: silver: assuming
int classify(double x, float y) {
  int finite = std::isfinite(x) && std::isfinite(y) ? 1 : 0;
  int odd = std::isnan(x) || std::isinf(y) ? 1 : 0;
  // analyzer: core.DivideZero: Silver antar ändliga flyttal i indata (NaN och oändligt är fynd där de uppstår)
  return 10 / (finite - odd);
}

// rules: SLV-69
// expect: stone: not silver: division by zero
int classify_wrong(double x) {
  int bad = std::isnan(x) ? 1 : 0;
  return 10 / bad;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"bucket", [] { return bucket(9.99) == 9 ? 0 : 1; }},
    {"bucket_closed", [] { return bucket_closed(10.0) == 0 ? 0 : 1; }},
    {"toward_zero", [] { return toward_zero(-2.5) == -2.0 ? 0 : 1; }},
    {"nearest", [] { return nearest(2.5f) == 3.0f ? 0 : 1; }},
    {"nearest_strict", [] { return nearest_strict(2.5f) == 3.0f ? 0 : 1; }},
    {"classify", [] { return classify(1.0, 2.0f) == 10 ? 0 : 1; }},
    {"classify_wrong", [] { return classify_wrong(1.0) == 0 ? 0 : 1; }})
#endif
