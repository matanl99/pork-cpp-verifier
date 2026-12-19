// pork-args: --silver
//
// A postcondition names the parameters. A local variable in an inner block
// with the name of a parameter, or with a name the translation gives its
// own copies (`pork_old_x`), does not change what the check at a return
// there reads: a broken postcondition is still found, and a caller relying
// on it is not Silver.

#include <pork/annotations.hpp>

// rules: SLV-18, SLV-2
// expect: stone: not silver: postcondition of 'hidden_copy'
int hidden_copy(int x) {
  PORK_POST(int r, r == x);
  {
    int pork_old_x = x;
    return pork_old_x - x;
  }
}

// rules: SLV-18
// expect: stone: not silver: postcondition of 'hidden_reference'
int hidden_reference(int& x) {
  PORK_POST(int r, r == x);
  {
    int zero = 0;
    int& x = zero;
    return x;
  }
}

// rules: SLV-18
// expect: silver
int hidden_kept(int& x) {
  PORK_POST(int r, r == x);
  {
    int y = x;
    {
      int x = 0;
      y = y + x;
    }
    return y;
  }
}

// rules: SLV-18
// expect: stone: not silver: relies on the unproven postcondition of 'hidden_copy'
int caller() { return 10 / hidden_copy(1); }
