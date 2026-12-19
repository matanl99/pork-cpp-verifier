// pork-args: --silver
//
// Härledd klass som const-bas i Silver (SLV-46): en kopia av basdelen, fält
// för fält ur den platta C-structen. A non-const base in a call: the base
// part in a temporary, written back after the call.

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
  // rules: SLV-46
  // expect: silver
  void set(int v) { a = v; }
  // rules: SLV-46
  // expect: silver
  int swap_out(int v) {
    int old = b;
    b = v;
    return old;
  }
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

// A non-const base: the base part is copied into a temporary before the
// call and back after it; the derived part is kept.
// rules: SLV-46
// expect: silver
void by_mut_ref(Derived& d) {
  d.c = 3;
  take_mut(d);
  assert(d.a == 1 && d.c == 3);
}

// rules: SLV-46
// expect: stone: not silver: arithmetic overflow
void mut_method(Derived& d) { d.bump(); }

// rules: SLV-46
// expect: silver
void mut_method_known(Derived& d) {
  PORK_PRE(d.a < 1000 && d.a >= 0);
  d.c = 9;
  d.bump();
  assert(d.a >= 1 && d.c == 9);
}

struct Counted : Base {
  int c;
  // `this` as a pointer to the base.
  // rules: SLV-46
  // expect: silver
  int set_from_c() {
    set(c);
    return swap_out(c);
  }
};

// rules: SLV-46
// expect: silver
int through_this(Counted& k) {
  k.c = 2;
  int r = k.set_from_c();
  assert(k.a == 2 && k.b == 2 && k.c == 2);
  return r;
}

// rules: SLV-46
// expect: silver
void put_second(Second& s) { s.s = 5; }

// rules: SLV-46
// expect: silver
void second_mut(Multi& m) {
  m.a = 1;
  m.m = 2;
  put_second(m);
  assert(m.s == 5 && m.a == 1 && m.m == 2);
}

// rules: SLV-46
// expect: silver
void deep_mut(Deep& x) {
  x.d = 8;
  take_mut(x);
  assert(x.a == 1 && x.d == 8);
}

// The write is copied back: a wrong claim about it is a finding.
// rules: SLV-46
// expect: stone: not silver: assertion 'd.a == 2'
void wrong_write(Derived& d) {
  take_mut(d);
  assert(d.a == 2);
}

// An interface stays as before: a call through it may change the derived
// part, which a copy of the base part would leave out.
struct Port {
  // rules: SLV-46
  // expect: silver
  virtual ~Port() = default;
  virtual void ping() = 0;
};
struct Pinger final : Port {
  int n = 0;
  // rules: SLV-46
  // expect: silver
  void ping() override { n = 1; }
};
// rules: SLV-46
// expect: stone: not silver: no contract for 'Port::ping (interface contract)'
void use_port(Port& p) { p.ping(); }
// rules: SLV-46
// expect: stone: not silver: cannot translate to C: conversion to the non-const base class Port (not translated yet)
void port_caller(Pinger& p) { use_port(p); }

// A const method of the base on `this` in the derived class, qualified or
// not, also from a method that is not const: the method gets a copy of the
// base part.
struct Reader : Base {
  int c;
  // rules: SLV-46
  // expect: silver
  int qualified() const {
    PORK_PRE(a < 1000 && a > -1000 && b < 1000 && b > -1000);
    return Base::diff();
  }
  // rules: SLV-46
  // expect: silver
  int unqualified() const {
    PORK_PRE(a < 1000 && a > -1000 && b < 1000 && b > -1000);
    return diff();
  }
  // rules: SLV-46
  // expect: silver
  int from_mutable() {
    PORK_PRE(a < 1000 && a > -1000 && b < 1000 && b > -1000);
    c = 1;
    return Base::diff() + c;
  }
};

// rules: SLV-46
// expect: silver
int read_through_this(Reader& r) {
  r.a = 5;
  r.b = 2;
  r.c = 0;
  int q = r.qualified();
  int u = r.unqualified();
  assert(q == 3 && u == 3);
  int m = r.from_mutable();
  assert(m == 4 && r.c == 1 && r.a == 5);
  return m;
}

// rules: SLV-46
// expect: stone: not silver: assertion 'q == 0'
int read_through_this_wrong(Reader& r) {
  r.a = 5;
  r.b = 2;
  int q = r.qualified();
  assert(q == 0);
  return q;
}
