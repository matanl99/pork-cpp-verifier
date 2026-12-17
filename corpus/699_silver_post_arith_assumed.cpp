// pork-args: --silver
//
// SLV-18: integer arithmetic in a postcondition that a caller assumes.
// The function's proof checks it at every return; at the call the result
// is arbitrary until the assumption, so that each operation is defined
// (no overflow, no division by zero, a shift distance in range) is assumed
// before it instead of checked.
#include <pork/annotations.hpp>

// rules: SLV-18
// expect: silver
int half_of(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r + r <= x && r + r >= x - 1);
  return x / 2;
}

// Without the overflow assumed, r + r would wrap for a large r and
// r <= 500 would not follow.
// rules: SLV-18
// expect: silver
int half_or_less(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r <= 500);
  return half_of(x);
}

// rules: SLV-18
// expect: silver
int tripled_same(int x) {
  PORK_PRE(x >= 0 && x <= 100);
  PORK_POST(int r, r * 3 == x * 3 && -r <= 0);
  return x;
}

// rules: SLV-18
// expect: silver
int at_most_hundred(int x) {
  PORK_PRE(x >= 0 && x <= 100);
  PORK_POST(int r, r <= 100);
  return tripled_same(x);
}

// rules: SLV-18
// expect: silver
int same_parts(int a) {
  PORK_PRE(a >= 1 && a <= 100);
  PORK_POST(int r, 100 / r == 100 / a && 100 % r == 100 % a && (r >> 1) == (a >> 1));
  return a;
}

// rules: SLV-18
// expect: silver
int positive_parts(int a) {
  PORK_PRE(a >= 1 && a <= 100);
  PORK_POST(int r, r >= 1);
  return same_parts(a);
}

// rules: SLV-18
// expect: silver
long long below_next(long long x) {
  PORK_PRE(x >= 0 && x < 1000);
  PORK_POST(long long r, r - 1 < x);
  return x;
}

// rules: SLV-18
// expect: silver
long long not_above(long long x) {
  PORK_PRE(x >= 0 && x < 1000);
  PORK_POST(long long r, r <= x);
  return below_next(x);
}

// The function's own proof still checks the arithmetic of its
// postcondition: x + x overflows for a large x.
// rules: SLV-18
// expect: stone: not silver (error): arithmetic overflow on signed *
// expect[esbmc]: stone: not silver (error): arithmetic overflow on signed +
int doubled(int x) {
  PORK_POST(int r, r == x + x);
  return x * 2;
}
