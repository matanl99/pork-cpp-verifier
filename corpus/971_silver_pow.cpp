// pork-args: --silver
// std-trust: builtin
//
// SLV-194: the contract for std::pow in contracts/std.c. A NaN result, a
// pole and an overflow are preconditions; the bound on the overflow is
// sufficient and not exact. The result is finite and on the right side of
// 1. Arguments of other arithmetic types go through double.

#include <cmath>

#include "pork/annotations.hpp"

// rules: SLV-194
// expect: silver: assuming std::pow
double cube(double x) {
  PORK_PRE(x >= -1e6 && x <= 1e6);
  return std::pow(x, 3);
}

// One plus a rate to a whole power is at least 1.
// rules: SLV-194
// expect: silver: assuming std::pow
double growth(double rate, int term) {
  PORK_PRE(rate >= 0.0 && rate <= 1.0 && term >= 1 && term <= 500);
  PORK_POST(double r, r >= 1.0);
  return std::pow(1. + rate, term);
}

// It can be exactly 1 (a rate of zero), so the denominator can be zero.
// rules: SLV-194
// expect: stone: not silver: floating-point division by zero
// expect[esbmc]: stone: not silver: arithmetic overflow on floating-point division
double factor(double rate, int term) {
  PORK_PRE(rate >= 0.0 && rate <= 1.0 && term >= 1 && term <= 500);
  double power = std::pow(1. + rate, term);
  return power / (power - 1.);
}

// rules: SLV-194
// expect: silver: assuming std::pow
float single(float x, float y) {
  PORK_PRE(x >= 0.5f && x <= 2.0f && y >= -10.0f && y <= 10.0f);
  return std::pow(x, y);
}

// rules: SLV-194
// expect: silver: assuming std::pow
double root(double x) {
  PORK_PRE(x >= 0.0 && x <= 1e100);
  return std::pow(x, 0.5);
}

// A negative number to a power that is not whole is NaN.
// rules: SLV-194
// expect: stone: not silver: precondition of 'std::pow': x >= 0 or y is a whole number
double negative_root(double x) {
  PORK_PRE(x >= -4.0 && x <= 4.0);
  return std::pow(x, 0.5);
}

// Zero to a negative power is a pole.
// rules: SLV-194
// expect: stone: not silver: precondition of 'std::pow': x != 0 or y > 0
double pole(double y) {
  PORK_PRE(y >= -2.0 && y <= 2.0);
  return std::pow(0.0, y);
}

// rules: SLV-194
// expect: stone: not silver: precondition of 'std::pow': no overflow
double too_large(double x) {
  PORK_PRE(x >= 1.0 && x <= 1e200);
  return std::pow(x, 2);
}

// The bound is not exact: 1.5 to the power 1100 is finite.
// rules: SLV-194
// expect: stone: not silver: precondition of 'std::pow': no overflow
double within_range_outside_the_bound() { return std::pow(1.5, 1100.0); }

// An underflow is no error.
// rules: SLV-194
// expect: silver: assuming std::pow
double tiny(double x) {
  PORK_PRE(x >= 0.0 && x <= 1e-200);
  PORK_POST(double r, r >= 0.0 && r <= 1.0);
  return std::pow(x, 5);
}

// rules: SLV-194
// expect: silver: assuming std::pow
double one(double x) {
  PORK_POST(double r, r == 1.0);
  return std::pow(x, 0);
}

// Nothing more is known of the value than its side of 1.
// rules: SLV-194
// expect: stone: not silver: postcondition of 'square'
double square(double x) {
  PORK_PRE(x >= 2.0 && x <= 3.0);
  PORK_POST(double r, r >= 4.0);
  return std::pow(x, 2);
}

// rules: SLV-194
// expect: silver: assuming std::pow
double whole_numbers(int x, int y) {
  PORK_PRE(x >= 1 && x <= 10 && y >= 0 && y <= 9);
  return std::pow(x, y);
}

// rules: SLV-194
// expect: silver: assuming std::pow
bool mixed(float x, double y, int n) {
  PORK_PRE(x >= 1.0f && x <= 2.0f && y >= 0.0 && y <= 9.0 && n >= 1 && n <= 9);
  PORK_POST(bool r, r);
  return std::pow(x, y) >= 1.0 && std::pow(x, n) >= 1.0 && std::pow(y, x) >= 0.0 && std::pow(n, y) >= 1.0 &&
         std::pow(n, x) >= 1.0;
}
