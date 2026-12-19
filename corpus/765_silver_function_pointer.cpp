// pork-args: --silver
//
// SLV-160, STN-203: a local function pointer is one of the functions it is
// given; a call through it is a call of that one.

#include <pork/annotations.hpp>

// rules: SLV-160
// expect: silver
int square_small(int a) {
  PORK_PRE(a > -1000 && a < 1000);
  return a * a;
}

// rules: SLV-160
// expect: silver
int halve(int a) { return a / 2; }

// rules: SLV-160
// expect: silver
int increment_small(int a) {
  PORK_PRE(a < 1000);
  return a + 1;
}

// rules: SLV-160, STN-203
// expect: silver
int apply_either(int a, bool square) {
  PORK_PRE(a > -1000 && a < 1000);
  int (*op)(int) = &halve;
  if (square) op = square_small;
  return (*op)(a);
}

// rules: SLV-160, STN-203
// expect: stone: not silver: precondition of 'increment_small'
int apply_unchecked(int a, bool up) {
  int (*op)(int) = halve;
  if (up) op = &increment_small;
  return op(a);
}

// rules: SLV-160, STN-203
// expect: silver
int apply_twice(int a) {
  PORK_PRE(a > -1000 && a < 1000);
  int (*op)(int) = halve;
  int first = op(a);
  op = square_small;
  return op(first);
}

// rules: SLV-160, STN-203
// expect: stone: not silver: arithmetic overflow
int sum_both(int a) {
  int (*op)(int) = halve;
  int first = op(a);
  op = &halve;
  return first + op(a) * 4;
}
