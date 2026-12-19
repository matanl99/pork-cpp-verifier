// pork-args: --silver
//
// SLV-33, STN-221: an assumption is proved like an assert, never assumed.

#include <pork/annotations.hpp>

// rules: SLV-33, STN-221
// expect: silver
int next(int a) {
  PORK_PRE(a > 0 && a < 100);
  [[assume(a > 0)]];
  return a + 1;
}

// rules: SLV-33, STN-221
// expect: stone: not silver (error): assumption 'a > 0'
int next_unchecked(int a) {
  PORK_PRE(a > -5 && a < 100);
  [[assume(a > 0)]];
  return a + 1;
}

// Without a precondition the assumption may be false.
// rules: SLV-33, STN-221
// expect: stone: not silver (error): assumption 'a < 100'
int bounded(int a) {
  [[assume(a < 100)]];
  return a + 1;
}
