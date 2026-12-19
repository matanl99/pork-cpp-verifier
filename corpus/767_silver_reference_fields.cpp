// pork-args: --silver
//
// SLV-162, STN-158: a reference field of an aggregate refers to the variable
// it is bound to; reads and writes through it see that variable.

#include <pork/annotations.hpp>

struct View {
  const int& value;
};

struct Slot {
  int& target;
  int weight;
};

// rules: SLV-162
// expect: silver
int needs_seven(int x) {
  PORK_PRE(x == 7);
  return x;
}

// rules: SLV-162, STN-158
// expect: silver
int read_parameter(int a) {
  View v{a};
  return v.value;
}

// The field sees a later change of the variable.
// rules: SLV-162, STN-158
// expect: stone: not silver: arithmetic overflow
int read_after_change(int a) {
  int x = a;
  View v{x};
  x = x / 2 + 1;
  return v.value * 4;
}

// rules: SLV-162, STN-158
// expect: silver
int write_through(int a) {
  PORK_PRE(a > 0 && a < 100);
  int x = 0;
  Slot s{x, a};
  s.target = 7;
  return needs_seven(x);
}

// rules: SLV-162, STN-158
// expect: stone: not silver: precondition of 'needs_seven'
int write_wrong(int a) {
  int x = 0;
  Slot s{x, a};
  s.target = 6;
  return needs_seven(x);
}

// A T& parameter is the caller's object.
// rules: SLV-162, STN-158
// expect: silver
void store_seven(int& out) {
  Slot s{out, 1};
  s.target = 7;
}

// rules: SLV-162
// expect: silver
int stored() {
  int x = 0;
  store_seven(x);
  return needs_seven(x);
}

// A copy refers to the same object.
// rules: SLV-162, STN-158
// expect: silver
int copied(int a) {
  PORK_PRE(a > 0 && a < 100);
  int x = a;
  View v{x};
  View w = v;
  x = 7;
  return needs_seven(w.value);
}

// rules: SLV-162, STN-158
// expect: stone: not silver: cannot translate to C: initializer list of a class with a reference field bound to something other than a local
int from_const_reference(const int& a) {
  View v{a};
  return v.value;
}
