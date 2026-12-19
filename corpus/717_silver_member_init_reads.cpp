// pork-args: --silver
//
// SLV-91, STN-104: a default member initializer that reads an earlier field
// reads the object being built. The object is built field by field, also
// outside a method, by a list that leaves fields out, and inside a method of
// another class, whose own fields stay its own: a field of the same name in
// the method's class is not the one the initializer reads.

#include <climits>

struct Range {
  int low = 1;
  int high = low + 9;
};

// rules: SLV-91, STN-104
// expect: silver
int default_built() {
  Range r;
  return r.high - r.low;
}

// rules: SLV-91, STN-104
// expect: silver
int value_built() {
  Range r{};
  return r.high;
}

// The list gives low; high takes its initializer from that low.
// rules: SLV-91, STN-104
// expect: silver
int list_built() {
  Range r{INT_MAX - 9};
  return r.high;
}

struct Pair {
  Range r;
  int k = 4;
};

// rules: SLV-91, STN-104
// expect: silver
int nested_built() {
  Pair p;
  return p.r.high + p.k;
}

struct Offset {
  int base = 5;
  // rules: SLV-91, STN-104
  // expect: stone: not silver: arithmetic overflow on signed + in r.high + self.base
  // expect[esbmc]: stone: not silver: arithmetic overflow on signed +
  int shifted() const {
    Range r;
    return r.high + base;
  }
};

struct Edge {
  int top = INT_MAX;
  int past = top + 1;
};

// The initializer overflows where it runs.
// rules: SLV-91, STN-104
// expect: stone: not silver: arithmetic overflow on signed + in pork_new.top + 1
// expect[esbmc]: stone: not silver: arithmetic overflow on signed +
int overflowing() {
  Edge e;
  return e.past;
}

struct Guarded {
  int top = 0;
  // Edge's initializer reads Edge's top (INT_MAX), not this top (0).
  // rules: SLV-91, STN-104
  // expect: stone: not silver: arithmetic overflow on signed + in pork_new.top + 1
  // expect[esbmc]: stone: not silver: arithmetic overflow on signed +
  int past() const {
    if (top != 0) return 0;
    Edge e;
    return e.past;
  }

  // An explicit initializer in the list is the method's expression: top is
  // this top, and the omitted field reads the new object's top.
  // rules: SLV-91, STN-104
  // expect: silver
  int listed() const {
    if (top < 0 || top > 10) return 0;
    Edge e{top + 5};
    return e.past;
  }
};
