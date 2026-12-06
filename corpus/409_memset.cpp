// STN-17 (memset över hela objektet): `std::memset(&x, c, sizeof x)` som egen
// sats skriver hela x. Typen ska vara trivialt kopierbar utan pekare eller
// referenser; bool, enum och flyttal tillåter bara byten 0.
// std-trust: builtin
#include <cstring>

struct P { int x; int y; };
struct Q { P p; int z[2]; double d; char tag; };
struct B { bool flag; int n; };
enum class Color { red, green };
struct E { Color c; int n; };
struct R { const int* p; int n; };
struct H { P p; int n; };
struct F { float f; };
struct S {
  int n = 0;
  // rules: STN-17
  // expect: stone
  S() = default;
  // rules: STN-17
  // expect: stone
  S(const S&) : n(0) {}
};

// rules: STN-17
// expect: stone: assuming std::memset
int memset_struct() {
  P p;
  std::memset(&p, 0, sizeof p);
  return p.x + p.y;
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_type() {
  P p;
  std::memset(&p, 0, sizeof(P));
  return p.y;
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_array() {
  int a[4];
  std::memset(a, 0, sizeof a);
  return a[3];
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_nested() {
  Q q;
  std::memset(&q, 0, sizeof q);
  return q.p.x + q.z[1] + static_cast<int>(q.d) + q.tag;
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_unqualified() {
  P p;
  memset(&p, 0, sizeof p);
  return p.x;
}
// Varje bytemönster är ett giltigt heltal eller tecken.
// rules: STN-17
// expect: stone: assuming std::memset
int memset_bytes() {
  char buf[8];
  std::memset(buf, 'x', sizeof buf);
  unsigned u[2];
  std::memset(u, 0xff, sizeof u);
  return buf[7] + static_cast<int>(u[1] & 1u);
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_bool_enum_zero() {
  B b;
  std::memset(&b, 0, sizeof b);
  E e;
  std::memset(&e, 0, sizeof e);
  return (b.flag ? 1 : 0) + e.n;
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_initialized() {
  // expect-warning: the initialisation of 'p' has no effect
  P p{1, 2};
  std::memset(&p, 0, sizeof p);
  return p.x;
}
// rules: STN-17
// expect: stone: assuming std::memset
void clear(P& p) {
  std::memset(&p, 0, sizeof p);
}
// rules: STN-17
// expect: stone: assuming std::memset
int memset_scalar() {
  int x;
  std::memset(&x, 0, sizeof x);
  return x;
}
// Ett lån av ett fält i objektet: memset är en tilldelning av hela p, och
// en tilldelning gör inte ett lån av ett heltalsfält ogiltigt (som `p = P{}`).
// rules: STN-17
// expect: stone: assuming std::memset
int memset_while_borrowed() {
  // expect-warning: the initialisation of 'p' has no effect
  P p{1, 2};
  const int& r = p.x;
  std::memset(&p, 0, sizeof p);
  return r;
}

// rules: STN-17
// expect: not-stone: writes only part of 'a' with memset
int memset_part() {
  int a[4];
  std::memset(a, 0, 2 * sizeof(int));
  return a[3];
}
// rules: STN-17
// expect: not-stone: writes only part of 'p' with memset
int memset_wrong_size() {
  P p;
  std::memset(&p, 0, sizeof(int));
  return p.y;
}
// rules: STN-17
// expect: not-stone: with a byte that may not be 0, while it holds a bool
int memset_bool_nonzero() {
  B b;
  std::memset(&b, 1, sizeof b);
  return b.n;
}
// rules: STN-17
// expect: not-stone: with a byte that may not be 0, while it holds a bool
int memset_enum_nonzero() {
  E e;
  std::memset(&e, 3, sizeof e);
  return e.n;
}
// rules: STN-17
// expect: not-stone: with a byte that may not be 0, while it holds a bool
int memset_float_nonzero() {
  F f;
  std::memset(&f, 1, sizeof f);
  return static_cast<int>(f.f);
}
// rules: STN-17
// expect: not-stone: with a byte that may not be 0, while it holds a bool
int memset_runtime_value(int c) {
  B b;
  std::memset(&b, c, sizeof b);
  return b.n;
}
// rules: STN-17
// expect: not-stone: which holds a pointer
int memset_pointer_field() {
  R r;
  std::memset(&r, 0, sizeof r);
  return r.n;
}
// rules: STN-17
// expect: not-stone: which is not trivially copyable
int memset_not_trivial() {
  S s;
  std::memset(&s, 0, sizeof s);
  return s.n;
}
// rules: STN-17
// expect: not-stone: local variable 'q' has type void *
int memset_result_used() {
  P p;
  void* q = std::memset(&p, 0, sizeof p);
  return q != nullptr ? p.x : 0;
}
// rules: STN-17
// expect: not-stone: expression of type void *
int memset_in_expression() {
  P p{1, 2};
  return std::memset(&p, 0, sizeof p) != nullptr ? 1 : 0;
}
// rules: STN-17
// expect: not-stone: reads 'p.x' before writing it
int memset_one_path(bool c) {
  P p;
  if (c) std::memset(&p, 0, sizeof p);
  return p.x;
}
// Bara ett fält: h som helhet är inte skriven.
// rules: STN-17
// expect: not-stone: local variable 'h' is not initialized
int memset_field_only() {
  H h;
  std::memset(&h.p, 0, sizeof h.p);
  return h.n;
}
// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
int memset_through_field(H& h) {
  std::memset(&h.p, 0, sizeof(P));
  return h.p.x;
}
// rules: STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void memset_const_ref(const P& p) {
  std::memset(const_cast<P*>(&p), 0, sizeof p);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"memset_struct", [] { return memset_struct() == 0 ? 0 : 1; }},
    {"memset_type", [] { return memset_type() == 0 ? 0 : 1; }},
    {"memset_array", [] { return memset_array() == 0 ? 0 : 1; }},
    {"memset_nested", [] { return memset_nested() == 0 ? 0 : 1; }},
    {"memset_unqualified", [] { return memset_unqualified() == 0 ? 0 : 1; }},
    {"memset_bytes", [] { return memset_bytes() == 'x' + 1 ? 0 : 1; }},
    {"memset_bool_enum_zero", [] { return memset_bool_enum_zero() == 0 ? 0 : 1; }},
    {"memset_initialized", [] { return memset_initialized() == 0 ? 0 : 1; }},
    {"clear", [] { P p{1, 2}; clear(p); return p.x + p.y; }},
    {"memset_scalar", [] { return memset_scalar() == 0 ? 0 : 1; }},
    {"memset_while_borrowed", [] { return memset_while_borrowed() == 0 ? 0 : 1; }},
    {"memset_part", [] { return memset_part(); }},
    {"memset_wrong_size", [] { return memset_wrong_size(); }},
    {"memset_one_path", [] { return memset_one_path(false); }},
    {"memset_field_only", [] { return memset_field_only(); }})
#endif
