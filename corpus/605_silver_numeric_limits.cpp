// pork-args: --silver
// std-trust: builtin
//
// SLV-137: std::numeric_limits<T>::max(), min(), lowest(), epsilon() and
// the other static members for an arithmetic T are constexpr and take
// nothing, so Silver gives their values as constants. An overflow check
// written with them proves; before, each call was an unknown value and the
// check itself overflowed. infinity() and quiet_NaN() have no constant in
// C, and long double none that pork writes: they stay calls without a
// contract.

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
// expect[esbmc]: stone: not silver: arithmetic overflow on signed - at 605_silver_numeric_limits.cpp:34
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
// expect: stone: not silver: no contract for 'std::numeric_limits::infinity'
float no_constant() { return std::numeric_limits<float>::infinity(); }
