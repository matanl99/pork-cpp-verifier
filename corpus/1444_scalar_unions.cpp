// STN-268: scalar unions are value types in Stone. What Silver checks of
// the active member (SLV-254) is a later step: Silver refuses unions here
// (1446). Bronze's flow takes a union as one place: a store to a member
// keeps the union's other bytes, and a read of any member reads them all.
// C's forms are in 1445.
#include <cstdint>
#include <pork/annotations.hpp>
#include <string>

union U { std::int32_t i; float f; };
struct Pt { int x; int y; };
union P { Pt p; std::uint32_t w[2]; };
// A tagged union: an anonymous union member is a field of Num.
struct Num { int tag; union { std::int64_t i; double d; }; };
union Defaulted { int i = 7; float f; };
union Special { int i; float f; Special() = default; Special(const Special&) = default; };

// rules: STN-268
// expect: stone
int read_i(U u) { return u.i; }

// rules: STN-268
// expect: stone
U designated() {
  U u{.f = 1.5f};
  return u;
}

// rules: STN-268, STN-15
// expect: stone
int assign_then_read() {
  U u{};
  u.i = 3;
  return u.i;
}

// rules: STN-268
// expect: stone
double num(const Num& n) { return n.tag == 0 ? static_cast<double>(n.i) : n.d; }

// rules: STN-268
// expect: stone
int part_store(P p) {
  p.p.x = 2;
  return p.p.x;
}

// rules: STN-268
// expect: stone
int element() {
  U a[2] = {};
  a[1].i = 5;
  return a[1].i;
}

// rules: STN-268
// expect: stone
int defaulted() {
  Defaulted d{};
  Special s{};
  s.i = d.i;
  return s.i;
}

// A reference to a member lends the union; the store to another member
// is Silver's to judge (SLV-254 (e)), not a loan conflict.
// rules: STN-268
// expect: stone
int through_reference(int k) {
  U u{.i = k};
  int& r = u.i;
  r += 4;
  return u.i;
}

// rules: STN-268, STN-15
// expect: not-stone: local variable 'u' is not initialized
int uninitialized() {
  U u;
  u.i = 1;
  return u.i;
}

union WithPointer { int* p; int i; };
union WithString {
  std::string s;
  int i;
  // rules: STN-268
  // expect: not-stone: member of non-object type WithString
  WithString() {}
  // rules: STN-268
  // expect: not-stone: member of non-object type WithString
  ~WithString() {}
};
union WithMethod {
  int i;
  float f;
  // rules: STN-268
  // expect: not-stone: member of non-object type WithMethod
  int get() const { return i; }
};
union WithBits { unsigned a : 3; unsigned b; };
union Nested { U u; int i; };

// rules: STN-268
// expect: not-stone: member 'p' of WithPointer is a pointer (STN-268; std::variant holds such alternatives)
int pointer_member(WithPointer w) { return w.i; }

// rules: STN-268
// expect: not-stone: (WithString has a user-provided constructor (STN-268; std::variant holds such alternatives)
int string_member(const WithString& w) { return w.i; }

// rules: STN-268
// expect: not-stone: WithMethod has the member function 'get' (STN-268; std::variant holds such alternatives)
int method(WithMethod w) { return w.i; }

// rules: STN-268
// expect: not-stone: member 'a' of WithBits is a bit-field (STN-268; std::variant holds such alternatives)
unsigned bits(WithBits w) { return w.b; }

// rules: STN-268
// expect: not-stone: member 'u' of Nested is a union (STN-268; std::variant holds such alternatives)
int nested(Nested n) { return n.i; }

// rules: STN-268, BRZ-6
// expect: bronze
std::int32_t pun(float x) {
  PORK_DEPENDS_RESULT(x);
  U u{};
  u.f = x;
  return u.i;
}

// The member read is the union: the store of x reaches it.
// rules: STN-268, BRZ-6
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
std::int32_t hidden(float x, std::int32_t k) {
  PORK_DEPENDS_RESULT(k);
  U u{};
  u.f = x;
  return u.i + k;
}

// A store to a member keeps what the union held: the old bytes reach the
// result through the other member's bytes.
// rules: STN-268, BRZ-6
// expect: stone: not bronze: the result depends on n.(anonymous), which PORK_DEPENDS does not allow
// expect-violation
std::int64_t kept(Num n, int t) {
  PORK_DEPENDS_RESULT(t);
  n.tag = t;
  n.d = 1.0;
  return n.i + n.tag;
}

// A store through a reference to a narrower member keeps the rest of the
// union: the result still depends on x.
union Wide { std::int64_t l; std::int32_t s; };

// rules: STN-268, BRZ-6
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
std::int64_t narrow_store(std::int64_t x) {
  PORK_DEPENDS_RESULT();
  Wide w{.l = x};
  std::int32_t& r = w.s;
  r = 0;
  return w.l;
}

// A reference to a member is a loan of the union: a store to another
// member, or to the union or what holds it, ends the borrowed member's
// lifetime ([class.union], [basic.life]). The same member, or another
// field next to the union, does not.
union D { int i; double d; };
struct Tagged { int tag; union { int i; float f; }; };
struct Holder { int tag; D u; };

// rules: STN-268, STN-62
// expect: not-stone: changes 'u.d' while 'r' borrows 'u.i' and is used later
int ref_then_other(D& u) {
  int& r = u.i;
  u.d = 1.0;
  return r;
}

// rules: STN-268, STN-62
// expect: not-stone: changes 'u' while 'r' borrows 'u.i' and is used later
int ref_then_whole(D& u, const D& v) {
  int& r = u.i;
  u = v;
  return r;
}

// rules: STN-268, STN-62
// expect: not-stone: changes 'u.d' while 'r' borrows 'u.i' and is used later
int const_ref_then_other(D& u) {
  const int& r = u.i;
  u.d = 2.0;
  return r;
}

// rules: STN-268
// expect: stone
int& member_of(D& u) { return u.i; }

// rules: STN-268, STN-62
// expect: not-stone: changes 'u.d' while 'r' borrows 'u.i' and is used later
int through_call(D& u) {
  int& r = member_of(u);
  u.d = 3.0;
  return r;
}

// rules: STN-268, STN-62
// expect: not-stone: changes 's.f' while 'r' borrows 's.i' and is used later
int anonymous_member(Tagged& s) {
  int& r = s.i;
  s.f = 1.0f;
  return r;
}

// rules: STN-268, STN-62
// expect: not-stone: changes 'h' while 'r' borrows 'h.u.i' and is used later
int holder_whole(Holder& h, const Holder& g) {
  int& r = h.u.i;
  h = g;
  return r;
}

// rules: STN-268
// expect: stone
int tag_next_to_union(Tagged& s) {
  int& r = s.tag;
  s.f = 1.0f;
  return r;
}

// rules: STN-268
// expect: stone
int same_member(D& u) {
  int& r = u.i;
  u.i = 4;
  return r;
}

// rules: STN-268
// expect: stone
int loan_ended(D& u) {
  {
    int& r = u.i;
    r = 2;
  }
  u.d = 1.0;
  return u.i;
}

// To the flow a union is one place: a store to a part of one member is
// read by a read of another (STN-268).
struct Pair { int x; int y; };
union Overlay { Pair p; int k[2]; };

// rules: STN-268, BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int through_other_member(int a, int b, int& out) {
  PORK_DEPENDS_RESULT(b);
  Overlay v{.k = {b, b}};
  v.k[0] = a;
  out = v.k[0];
  return v.p.x;
}

// A store to a member keeps the union's other bytes; a store to the whole
// union replaces them.
// rules: STN-268, BRZ-2
// expect: bronze
int only_b(int a, int b, int& out) {
  PORK_DEPENDS_RESULT(b);
  Overlay v{.k = {a, a}};
  out = v.p.x;
  v = Overlay{.k = {b, b}};
  return v.p.x;
}

// A braced union field is one value: the struct's other fields are their
// own places, the union reads all of its initialiser.
struct Labelled { int tag; Overlay v; };

// rules: STN-268, BRZ-2
// expect: bronze
int tag_only(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  Labelled h{b, {.k = {a, a}}};
  return h.tag;
}

// rules: STN-268, BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int union_part(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  Labelled h{b, {.k = {a, b}}};
  return h.v.k[1];
}
