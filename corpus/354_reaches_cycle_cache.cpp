// Types::reaches sparade ett provisoriskt false som cykelskydd. Med
// `struct A { B b; X x; }` och `struct B { std::vector<A> as; }` gav frågan
// reaches(A, X) (STN-161, vid `p.b.as.clear()` medan r lånar hx.x) att
// reaches(B, X) sparades som false, fast B når X genom A. En senare fråga i
// samma funktion, reaches(C, X) genom B, fick då fel svar: `wipe(hc.c, q)`
// godtogs fast q kan vara hc.c.b.as[0].x. Nu sparas false bara överst, som i
// loanBearing.

#include <vector>

struct X {
  int v;
};
struct A;
struct B {
  std::vector<A> as;
};
struct A {
  B b;
  X x;
};
struct C {
  B b;
};

struct HX {
  X& x;
  // rules: STN-53
  // expect: stone
  int get() const { return x.v; }
};
struct HC {
  C& c;
  // rules: STN-53
  // expect: stone: assuming
  int get() const { return static_cast<int>(c.b.as.size()); }
};

// rules: STN-62
// expect: stone: assuming
void wipe(C& c, X& q) {
  c.b.as.clear();
  q.v = 1;
}

// rules: STN-62, STN-161
// expect: not-stone: loans: operands 'c' and 'q' of the call to 'wipe' may be the same object and one is changed (line 52)
int after_other_question(HX& hx, HC& hc, A& p, X& q) {
  const int& r = hx.x.v;
  p.b.as.clear();
  const int n = r;
  wipe(hc.c, q);
  return q.v + n;
}

// rules: STN-62
// expect: not-stone: loans: operands 'c' and 'q' of the call to 'wipe' may be the same object and one is changed (line 59)
int alone(HC& hc, X& q) {
  wipe(hc.c, q);
  return q.v;
}

// rules: STN-161
// expect: stone: assuming
int distinct_parameter(HX& hx, A& p) {
  const int& r = hx.x.v;
  p.b.as.clear();
  return r;
}
