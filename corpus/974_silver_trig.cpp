// pork-args: --silver
// std-trust: builtin
//
// SLV-197: the contracts for std::sin, std::cos and std::tan in
// contracts/std.c. The result of a finite argument is finite, sin and cos
// lie in [-1, 1], cos is never zero, and tan does not overflow. An
// infinity is a precondition.

#include <cmath>
#include <limits>

#include "pork/annotations.hpp"

// rules: SLV-197
// expect: silver: assuming std::sin
double scaled(double x) {
  PORK_POST(double r, r >= -2.0 && r <= 2.0);
  return 2.0 * std::sin(x);
}

// rules: SLV-197
// expect: silver: assuming std::cos
float scaled_float(float x) {
  PORK_POST(float r, r >= -1.0f && r <= 3.0f);
  return 1.0f + 2.0f * std::cos(x);
}

// The value itself is not known.
// rules: SLV-197
// expect: stone: not silver: postcondition of 'not_the_value'
double not_the_value() {
  PORK_POST(double r, r > 0.8);
  return std::sin(1.0);
}

// No double is an odd multiple of pi/2.
// rules: SLV-197
// expect: silver: assuming std::cos
double secant(double x) { return 1.0 / std::cos(x); }

// rules: SLV-197
// expect: silver: assuming std::cos, std::sin
double tangent_by_hand(double x) { return std::sin(x) / std::cos(x); }

// rules: SLV-197
// expect: silver: assuming std::tan
double shifted(double x) { return std::tan(x) * 4.0 + 1.0; }

// sin of a zero is a zero.
// rules: SLV-197
// expect: stone: not silver: floating-point division by zero
// expect[esbmc]: stone: not silver: arithmetic overflow on floating-point division
double cosecant(double x) { return 1.0 / std::sin(x); }

// Away from zero the result is not zero, but how small it is is not known.
// rules: SLV-197
// expect: stone: not silver: arithmetic overflow on floating-point division
double cosecant_away_from_zero(double x) {
  PORK_PRE(x >= 0.5 && x <= 1.0);
  return 1.0 / std::sin(x);
}

// rules: SLV-197
// expect: stone: not silver: floating-point division by zero
// expect[esbmc]: stone: not silver: arithmetic overflow on floating-point division
double cotangent(double x) { return 1.0 / std::tan(x); }

// rules: SLV-197
// expect: silver: assuming std::cos, std::sin, std::tan
double at_zero() {
  PORK_POST(double r, r == 1.0);
  return std::sin(0.0) + std::cos(0.0) + std::tan(0.0);
}

// A whole number is converted to double.
// rules: SLV-197
// expect: silver: assuming std::cos
double of_a_whole_number(int n) {
  PORK_POST(double r, r >= 1.0 && r <= 3.0);
  return 2.0 + std::cos(n);
}

// rules: SLV-197
// expect: stone: not silver: precondition of 'std::sin': x is not an infinity
double of_infinity() { return std::sin(std::numeric_limits<double>::infinity()); }

// rules: SLV-197
// expect: stone: not silver: precondition of 'std::tan': x is not an infinity
float of_minus_infinity() { return std::tan(-std::numeric_limits<float>::infinity()); }
