// SLV-21: a trusted function's contract is a C contract. A PORK_PRE or
// PORK_POST in its body is not analysed, neither checked at the calls nor
// assumed by the callers: pork warns at each, so that no one takes it for
// the contract.

#include <pork/annotations.hpp>

// rules: SLV-21
// expect: trusted
PORK_TRUSTED int half(int x) {
  // expect-warning: PORK_PRE in the trusted function 'half' is not used: give its contract in a --contracts file
  PORK_PRE(x >= 0);
  // expect-warning: PORK_POST in the trusted function 'half' is not used: give its contract in a --contracts file
  PORK_POST(int r, r >= 0 && r <= x);
  return x - 100;
}

// rules: SLV-21
// expect: stone: assuming half
int use(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  return half(x) + 1;
}

struct Meter {
  int level = 0;
  // rules: SLV-21
  // expect: trusted
  PORK_TRUSTED int read() const {
    // expect-warning: PORK_POST in the trusted function 'Meter::read' is not used: give its contract in a --contracts file
    PORK_POST(int r, r >= 0);
    return level;
  }
};

// Not trusted: its contract is its own, and no warning.
// rules: SLV-21
// expect: stone
int twice(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r == 2 * x);
  return 2 * x;
}
