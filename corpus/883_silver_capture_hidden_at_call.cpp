// pork-args: --silver
//
// A lambda that captures a variable by reference reads that variable at a
// call, also where a local of an inner block has the same name: the
// division by zero is found as without the inner local. Sibling scopes
// with the same name do not hide each other.

#include <pork/annotations.hpp>

// rules: SLV-2, SLV-6
// expect: stone: not silver: division by zero
int captured_hidden() {
  int x = 0;
  auto read = [&x]() { return x; };
  {
    int x = 1;
    return 10 / (read() + x - 1);
  }
}

// rules: SLV-2
// expect: silver
int captured_hidden_kept() {
  int x = 2;
  auto read = [&x]() { return x; };
  {
    int x = 0;
    return 10 / (read() + x);
  }
}

// rules: SLV-2
// expect: silver
int sibling_loops(int n) {
  PORK_PRE(n >= 0 && n <= 4);
  int s = 0;
  for (int i = 0; i < n; ++i) s = s + i;
  for (int i = 0; i < n; ++i) s = s + i;
  return s;
}
