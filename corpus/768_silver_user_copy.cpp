// pork-args: --silver
//
// SLV-40: a user-provided copy constructor and copy assignment operator are
// called where they run, so a proof sees the values they make.

#include <pork/annotations.hpp>

struct Stamped {
  int generation;
  // rules: SLV-40
  // expect: silver
  explicit Stamped(int g) : generation(g) {}
  // rules: SLV-40
  // expect: silver
  Stamped(const Stamped& other) : generation(other.generation + 1) { PORK_PRE(other.generation < 1000); }
  // rules: SLV-40
  // expect: silver
  Stamped& operator=(const Stamped& other) {
    PORK_PRE(other.generation < 1000);
    generation = other.generation + 10;
    return *this;
  }
};

// rules: SLV-40
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-40
// expect: silver
int generation_of(Stamped s) { return s.generation; }

// rules: SLV-40
// expect: silver
int copied_once() {
  Stamped a{1};
  Stamped b = a;
  return expect_value(b.generation, 2);
}

// rules: SLV-40
// expect: stone: not silver: precondition of 'expect_value'
int copy_ignored() {
  Stamped a{1};
  Stamped b = a;
  return expect_value(b.generation, 1);
}

// rules: SLV-40
// expect: silver
int passed_by_value() {
  Stamped a{5};
  return expect_value(generation_of(a), 6);
}

// rules: SLV-40
// expect: silver
int assigned() {
  Stamped a{1};
  // expect-warning: the initialisation of 'b' has no effect
  Stamped b{7};
  b = a;
  return expect_value(b.generation, 11);
}

// A capture by copy runs the copy constructor when the lambda is made.
// rules: SLV-40
// expect: stone: not silver: precondition of 'expect_value'
int captured() {
  Stamped a{1};
  auto read = [a]() { return a.generation; };
  // expect-warning: the assignment to 'a.generation' has no effect
  a.generation = 50;
  return expect_value(read(), 1);
}

// rules: SLV-40
// expect: stone: not silver: precondition of 'Stamped::Stamped'
int copy_unchecked(int g) {
  Stamped a{g};
  Stamped b = a;
  return b.generation;
}

struct Pair {
  Stamped left;
  int right;
};

// rules: SLV-40
// expect: stone: not silver: cannot translate to C: implicit copy or move of Pair, which runs a user-provided copy or move constructor
int enclosing(int x) {
  Stamped s{x};
  Pair p{Stamped{0}, 1};
  Pair q = p;
  return q.right + s.generation;
}
