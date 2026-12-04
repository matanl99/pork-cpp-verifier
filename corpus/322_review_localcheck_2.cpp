// LocalCheck, granskning 2026-12-04, punkt 4–9: initiering och kastar.
#include <string>

// 4: ett fält med egen standardkonstruktor granskas i den.
struct Inner {
  int v;
  // rules: STN-66
  // expect: stone
  Inner() : v(0) {}
};
struct Outer {
  Inner i;
  int k = 0;
};
// rules: STN-66
// expect: stone
int own_inner() {
  Outer o;
  return o.k;
}
struct BadInner {
  int v;
  // rules: STN-66
  // expect: not-stone: field 'v' of BadInner is not initialized by the constructor
  BadInner() {}
};
struct Outer2 {
  BadInner i;
};
// rules: STN-66
// expect: not-stone: calls non-stone 'BadInner::BadInner'
int bad_inner() {
  Outer2 o;
  return o.i.v;
}

// 5: A() nollar x före den implicita konstruktorn.
struct A {
  int x;
  std::string s;
};
// rules: STN-66
// expect: stone: assuming
std::size_t value_init() {
  A a = A();
  return a.s.size() + static_cast<std::size_t>(a.x);
}
// rules: STN-66
// expect: not-stone: field 'x' of A is not initialized
std::size_t default_init() {
  A a;
  return a.s.size() + static_cast<std::size_t>(a.x);
}

// 6: ett namnlöst bitfält kan inte initieras.
struct Bits {
  int a : 3;
  int : 5;
  int b;
  // rules: STN-66
  // expect: stone
  Bits() : a(0), b(0) {}
};

// 7: rätt meddelande för en delegerande initierare.
struct D {
  int v;
  // rules: STN-66
  // expect: stone
  int helper() const { return 1; }
  // rules: STN-66
  // expect: stone
  D(int a) : v(a) {}
  // rules: STN-66
  // expect: not-stone: delegating initializer uses *this
  D() : D(helper()) {}
};

// 8: en tom klass har inget att initiera.
struct Empty {};
struct H {
  Empty e;
  int x;
  // rules: STN-66
  // expect: stone
  H() : x(0) {}
};

// 9: en kast som tar bort const.
// rules: STN-20
// expect: not-stone: cast removes const
void remove_const(const int& x) { (int&)x = 5; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"own_inner", [] { return own_inner(); }}, {"value_init", [] { return static_cast<int>(value_init()); }},
               {"Bits::Bits", [] { Bits b; return b.a + b.b; }}, {"H::H", [] { H h; return h.x; }})
#endif
