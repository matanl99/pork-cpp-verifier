// pork-args: --silver
#include <cassert>

// An unnamed parameter has a name of its own in C, by its place: the body
// clang writes for a defaulted comparison of two unnamed parameters reads
// each of them ([class.eq]), not the first one twice.

struct P {
  int k;
  int p;
  // rules: SLV-2
  // expect: silver
  friend bool operator==(const P&, const P&) = default;
};

struct Q {
  int k;
  int p;
  // rules: SLV-2
  // expect: silver
  bool operator==(const Q&) const = default;
};

// rules: SLV-2
// expect: stone: not silver (error): assertion 'a == b'
bool friend_differs() {
  P a{3, 30};
  P b{3, 31};
  assert(a == b);
  return true;
}

// rules: SLV-2
// expect: silver
bool friend_same() {
  P a{3, 30};
  P b{3, 30};
  assert(a == b);
  assert(a != P{4, 30});
  return true;
}

// rules: SLV-2
// expect: stone: not silver (error): assertion 'a == b'
bool member_differs() {
  Q a{3, 30};
  Q b{3, 31};
  assert(a == b);
  return true;
}

// rules: SLV-2
// expect: silver
bool member_same() {
  Q a{3, 30};
  Q b{3, 30};
  assert(a == b);
  return true;
}
