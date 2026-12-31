// pork-args: --silver
// std-trust: builtin
//
// SLV-137: std::numeric_limits<T>::max(), min(), lowest(), epsilon() and
// the other static members for an arithmetic T are constexpr and take
// nothing, so Silver gives their values as constants. An overflow check
// written with them proves; before, each call was an unknown value and the
// check itself overflowed. infinity() is the compiler's constant for it, as
// the macros INFINITY and HUGE_VAL are. quiet_NaN() is a NaN value
// (SLV-212). The target format of long double values is unsupported in
// the proof model (SLV-2).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

#include "pork/annotations.hpp"

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
bool fits_add(int a, int b) {
  return b >= 0 ? a <= std::numeric_limits<int>::max() - b : a >= std::numeric_limits<int>::min() - b;
}

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
int add_checked(int a, int b) {
  PORK_PRE(fits_add(a, b));
  return a + b;
}

// The value is the real one: below min() is still an overflow.
// rules: SLV-137
// expect: stone: not silver: arithmetic overflow on signed - in
// expect[esbmc]: stone: not silver: arithmetic overflow on signed - at 605_silver_numeric_limits.cpp:37
int below_min(int a) { return std::numeric_limits<int>::min() - a; }

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
long above_lowest() { return std::numeric_limits<long>::lowest() + 1; }

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
unsigned all_ones() { return std::numeric_limits<unsigned>::max(); }

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
std::int8_t small_max() { return std::numeric_limits<std::int8_t>::max(); }

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
bool bool_max() { return std::numeric_limits<bool>::max(); }

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
double one_over_epsilon() { return 1.0 / std::numeric_limits<double>::epsilon(); }

// The largest double times more than one overflows.
// rules: SLV-137
// expect: stone: not silver: arithmetic overflow on floating-point multiplication
double past_max(double x) {
  PORK_PRE(x > 1.0);
  return std::numeric_limits<double>::max() * x;
}

// rules: SLV-137
// expect: silver: assuming std::numeric_limits
float infinite() { return std::numeric_limits<float>::infinity(); }

// The start value of a search for the least.
// rules: SLV-137
// expect: silver: assuming std::min, std::numeric_limits
double least(double a, double b) {
  double scale = std::numeric_limits<double>::infinity();
  scale = std::min(scale, a);
  return std::min(scale, b);
}

// The value is the real one: every finite number is below it, so the
// postcondition fails.
// rules: SLV-137
// expect: stone: not silver: postcondition of 'never_below'
bool never_below(double x) {
  PORK_POST(bool r, !r);
  return x < std::numeric_limits<double>::infinity();
}

// Zero times infinity is a NaN, in either order of the operands (SLV-196).
// rules: SLV-137, SLV-196
// expect: stone: not silver: NaN on * in x *
// expect[esbmc]: stone: not silver: NaN on
double scaled(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  return x * std::numeric_limits<double>::infinity();
}

// rules: SLV-137, SLV-196
// expect: stone: not silver: NaN on *
// expect[esbmc]: stone: not silver: NaN on
double scaled_from_the_left(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  return std::numeric_limits<double>::infinity() * x;
}

// rules: SLV-137, SLV-196
// expect: stone: not silver: NaN on *
// expect[esbmc]: stone: not silver: NaN on
double through_a_variable(double x) {
  PORK_PRE(x >= 0.0 && x <= 1.0);
  double scale = std::numeric_limits<double>::infinity();
  scale = x * scale;
  return scale < 1.0 ? scale : 1.0;
}

// rules: SLV-137, SLV-196
// expect: stone: not silver: NaN on *
// expect[esbmc]: stone: not silver: NaN on
float scaled_by_the_macro(float x) {
  PORK_PRE(x >= 0.0f && x <= 1.0f);
  return x * HUGE_VALF;
}

// Away from zero the product is the infinity.
// rules: SLV-137, SLV-196
// expect: silver: assuming std::numeric_limits
double scaled_away_from_zero(double x) {
  PORK_PRE(x >= 0.5 && x <= 1.0);
  return x * std::numeric_limits<double>::infinity();
}

// rules: SLV-137
// expect: stone: not silver: NaN on
double difference() {
  double a = std::numeric_limits<double>::infinity();
  return a - a;
}

// rules: SLV-137
// expect: stone: not silver: float-to-integer conversion out of range
int as_int() { return static_cast<int>(-std::numeric_limits<double>::infinity()); }

// rules: SLV-137
// expect: silver: assuming __builtin_inff
double macro() { return INFINITY; }

// rules: SLV-137
// expect: silver: assuming __builtin_huge_val
double huge() { return HUGE_VAL; }

// rules: SLV-137, SLV-212
// expect: silver: assuming std::numeric_limits
double no_constant() { return std::numeric_limits<double>::quiet_NaN(); }

// rules: SLV-137, SLV-2
// expect: stone: not silver: Silver does not handle long double values in the target's x87 80-bit format
long double wide() { return std::numeric_limits<long double>::infinity(); }
