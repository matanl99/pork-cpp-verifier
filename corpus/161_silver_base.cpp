// pork-args: --silver
//
// Härledd klass som const-bas i Silver (SLV-46): en kopia av basdelen, fält
// för fält ur den platta C-structen. Icke-const bas översätts inte än.

#include <cassert>

#include <pork/annotations.hpp>

struct Base {
  int a;
  int b;
  // rules: SLV-46
  // expect: silver
  int diff() const {
    PORK_PRE(a < 1000 && a > -1000 && b < 1000 && b > -1000);
    return a - b;
  }
  // rules: SLV-46
  // expect: stone: not silver: arithmetic overflow
  void bump() { a = a + 1; }
};

struct Derived : Base {
  int c;
};

struct Second {
  int s;
};

// Två baser: den andra ligger inte först i structen.
struct Multi : Base, Second {
  int m;
};

struct Deep : Derived {
  int d;
};

struct Empty {};

struct WithEmpty : Empty {
  int x;
};

// rules: SLV-46
// expect: silver
int take_base(const Base& x) { return x.a; }

// rules: SLV-46
// expect: silver
int base_b(Base x) { return x.b; }

// rules: SLV-46
// expect: silver
int take_second(const Second& s) { return s.s; }

// rules: SLV-46
// expect: silver
int take_empty(const Empty&) { return 1; }

// rules: SLV-46
// expect: silver
int by_const_ref(const Derived& d) {
  int r = take_base(d);
  assert(r == d.a);
  return r;
}

// rules: SLV-46
// expect: silver
int by_value(const Derived& d) {
  int r = base_b(d);
  assert(r == d.b);
  return r;
}

// rules: SLV-46
// expect: silver
int second_base(const Multi& m) {
  int r = take_second(m);
  assert(r == m.s);
  int q = take_base(m);
  assert(q == m.a);
  return r;
}

// rules: SLV-46
// expect: silver
int deep(const Deep& d) {
  int r = take_base(d);
  assert(r == d.a);
  return r;
}

// rules: SLV-46
// expect: silver
int const_method(const Derived& d) {
  PORK_PRE(d.a < 1000 && d.a > -1000 && d.b < 1000 && d.b > -1000);
  int r = d.diff();
  assert(r == d.a - d.b);
  return r;
}

// rules: SLV-46
// expect: silver
int slice(const Derived& d) {
  Base b = d;
  assert(b.a == d.a && b.b == d.b);
  return b.a;
}

// rules: SLV-46
// expect: silver
int empty_base(const WithEmpty& w) {
  PORK_PRE(w.x < 1000);
  return take_empty(w) + w.x;
}

// Kopian är rätt fält: fel fält ger ett fynd.
// rules: SLV-46
// expect: stone: not silver: assertion 'r == m.a'
int wrong_field(const Multi& m) {
  int r = take_second(m);
  assert(r == m.a);
  return r;
}

// rules: SLV-46
// expect: silver
void take_mut(Base& x) { x.a = 1; }

// rules: SLV-46
// expect: stone: not silver: cannot translate to C: conversion to the non-const base class Base (not translated yet)
void by_mut_ref(Derived& d) { take_mut(d); }

// rules: SLV-46
// expect: stone: not silver: cannot translate to C: conversion to the non-const base class Base (not translated yet)
void mut_method(Derived& d) { d.bump(); }
