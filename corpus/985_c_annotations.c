// pork-args: --silver
//
// The annotations in C: <pork/annotations.h>. PORK_PRE, PORK_LOOP_INVARIANT,
// PORK_EQUIVALENT (tests/check_diamond.py) and PORK_STONE work as in C++; the header's conditions on
// the compiler are pork's, not the program's (STN-128).

#include <pork/annotations.h>

// rules: SLV-21
// expect: silver
int half(int a) {
  PORK_PRE(a >= 0);
  return a / 2;
}

// rules: SLV-21
// expect: silver
int half_of_four(void) { return half(4); }

// rules: SLV-21
// expect: stone: not silver (error): precondition of 'half'
int half_of_minus_one(void) { return half(-1); }

// rules: SLV-125
// expect: silver
int sum_below(int n) {
  PORK_PRE(n >= 0 && n <= 1000);
  int s = 0;
  for (int i = 0; i < n; ++i) {
    PORK_LOOP_INVARIANT(s == i * (i - 1) / 2 && i <= n);
    s += i;
  }
  return s;
}

// rules: SLV-125
// expect: stone: not silver (error): loop invariant: PORK_LOOP_INVARIANT holds at the start of every round
int sum_wrong(int n) {
  PORK_PRE(n >= 0 && n <= 1000);
  int s = 0;
  for (int i = 0; i < n; ++i) {
    PORK_LOOP_INVARIANT(s == i);
    s += i;
  }
  return s;
}

// rules: STN-1
// expect: silver
PORK_STONE int twice(int a) { return a < 1000 && a > -1000 ? 2 * a : 0; }
