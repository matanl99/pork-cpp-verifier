// pork-args: --silver
// std-trust: builtin
//
// SLV-195: the contracts for std::lround and std::llround in
// contracts/std.c are exact: the nearest whole number, halfway away from
// zero. A value that rounds outside the type is a precondition.

#include <cmath>
#include <cstdint>

#include "pork/annotations.hpp"

// Any finite double: most do not fit.
// rules: SLV-195
// expect: stone: not silver: precondition of 'std::lround': the rounded value fits in long
long any(double x) { return std::lround(x); }

// rules: SLV-195
// expect: silver: assuming std::lround
long bounded(double x) {
  PORK_PRE(x >= -1e15 && x <= 1e15);
  return std::lround(x);
}

// rules: SLV-195
// expect: silver: assuming std::lround
long half_up() {
  PORK_POST(long r, r == 3);
  return std::lround(2.5);
}

// rules: SLV-195
// expect: silver: assuming std::lround
long half_down() {
  PORK_POST(long r, r == -3);
  return std::lround(-2.5);
}

// Not to even.
// rules: SLV-195
// expect: stone: not silver: postcondition of 'to_even'
long to_even() {
  PORK_POST(long r, r == 2);
  return std::lround(2.5);
}

// rules: SLV-195
// expect: silver: assuming std::lround
long of_float(float x) {
  PORK_PRE(x >= 0.0f && x <= 100.0f);
  PORK_POST(long r, r >= 0 && r <= 100);
  return std::lround(x);
}

// rules: SLV-195
// expect: silver: assuming std::llround
long long wide(double x) {
  PORK_PRE(x >= -9e18 && x <= 9e18);
  return std::llround(x);
}

// rules: SLV-195
// expect: stone: not silver: precondition of 'std::llround': the rounded value fits in long long
long long too_wide(double x) {
  PORK_PRE(x >= 0.0 && x <= 1e19);
  return std::llround(x);
}

// An amount and its interest in whole units.
// rules: SLV-195
// expect: silver: assuming std::lround
std::int64_t with_interest(std::int64_t principal, double rate) {
  PORK_PRE(principal >= 0 && principal <= 1000000000000 && rate >= 0.0 && rate <= 1.0);
  return principal + std::lround(principal * rate);
}

// rules: SLV-195
// expect: silver: assuming std::lround
long of_a_whole_number(int x) {
  PORK_POST(long r, r == x);
  return std::lround(x);
}

// Below 9.5 the index is at most 9.
// rules: SLV-195
// expect: silver: assuming std::lround
int index(double x) {
  PORK_PRE(x >= 0.0 && x <= 9.4);
  const int table[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  return table[std::lround(x)];
}

// 9.5 rounds to 10.
// rules: SLV-195
// expect: stone: not silver: array index out of bounds
// expect[esbmc]: stone: not silver: array bounds violated
int index_past(double x) {
  PORK_PRE(x >= 0.0 && x <= 9.5);
  const int table[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  return table[std::lround(x)];
}
