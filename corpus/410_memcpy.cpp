// STN-17, STN-39 (memcpy och memmove över hela objekt): `std::memcpy(&x, &y,
// sizeof x)` som egen sats är `x = y` för samma trivialt kopierbara typ utan
// pekare, eller en omtolkning av bitar där källan saknar utfyllnad och målet
// godtar varje bitmönster. memcpy: x och y är inte samma objekt.
// std-trust: builtin
#include <cstring>

struct P { int x; int y; };
struct Q { P p; int z[2]; double d; char tag; };
struct Pad { char c; int n; };
struct R { const int* p; int n; };
struct S {
  int n = 0;
  // rules: STN-17
  // expect: stone
  S() = default;
  // rules: STN-17
  // expect: stone
  S(const S&) : n(0) {}
};

// ---- a) hela objektet, samma typ
// rules: STN-17
// expect: stone: assuming std::memcpy
int copy_struct(const P& b) {
  P a;
  std::memcpy(&a, &b, sizeof a);
  return a.x + a.y;
}
// rules: STN-17
// expect: stone: assuming std::memcpy
int copy_nested(const Q& b) {
  Q a;
  std::memcpy(&a, &b, sizeof(Q));
  return a.p.y + a.z[1];
}
// rules: STN-17
// expect: stone: assuming std::memcpy
int copy_array() {
  int src[3] = {1, 2, 3};
  int dst[3];
  std::memcpy(dst, src, sizeof dst);
  return dst[2];
}
// rules: STN-17
// expect: stone: assuming std::memcpy
char copy_literal() {
  char buf[4];
  std::memcpy(buf, "abc", sizeof buf);
  return buf[1];
}
// Utfyllnad följer med i en kopia av samma typ ([basic.types.general]/3).
// rules: STN-17
// expect: stone: assuming std::memcpy
int copy_padded(const Pad& b) {
  Pad a;
  std::memcpy(&a, &b, sizeof a);
  return a.n;
}
// rules: STN-17
// expect: stone: assuming std::memcpy
void copy_out(P& a, const P& b) {
  std::memcpy(&a, &b, sizeof a);
}
// rules: STN-17
// expect: stone: assuming std::memcpy
int nested_local() {
  Q b{};
  Q a;
  std::memcpy(&a, &b, sizeof a);
  return a.p.x;
}
// memmove får överlappa.
// rules: STN-17
// expect: stone: assuming std::memmove
int move_same() {
  int a[4] = {1, 2, 3, 4};
  std::memmove(a, a, sizeof a);
  return a[3];
}
// rules: STN-17
// expect: stone: assuming std::memcpy
void caller_diff() {
  // expect-warning: the initialisation of 'p' has no effect
  P p{1, 2};
  // expect-warning: the initialisation of 'q' has no effect
  P q{3, 4};
  // expect-warning: the call of 'copy_out' has no effect
  copy_out(p, q);
}

// ---- b) omtolkning av bitar
// rules: STN-39
// expect: stone: assuming iec559 float, std::memcpy
unsigned float_bits(float f) {
  unsigned u;
  std::memcpy(&u, &f, sizeof u);
  return u;
}
// rules: STN-39
// expect: stone: assuming iec559 double, std::memcpy
double from_bits(unsigned long long u) {
  double d;
  std::memcpy(&d, &u, sizeof d);
  return d;
}
// rules: STN-39
// expect: stone: assuming iec559 float, std::memcpy
float bytes_to_float() {
  unsigned char b[4] = {0, 0, 128, 63};
  float f;
  std::memcpy(&f, b, sizeof f);
  return f;
}

// ---- underkända
// rules: STN-17
// expect: not-stone: local variable 'b' is not initialized: the function reads 'b' before writing it
int copy_uninit() {
  P b;
  P a;
  std::memcpy(&a, &b, sizeof a);
  return a.x;
}
// rules: STN-17
// expect: not-stone: local variable 'b' is not initialized: the function reads 'b' before writing it
int copy_uninit_nested() {
  Q b;
  Q a;
  std::memcpy(&a, &b, sizeof a);
  return a.p.x;
}
// rules: STN-17
// expect: not-stone: writes only part of 'a' with memcpy
int copy_part(const P& b) {
  P a;
  std::memcpy(&a, &b, sizeof(int));
  return a.y;
}
// rules: STN-17
// expect: not-stone: memcpy from 'p' to itself: the objects shall not overlap (memmove allows it)
int copy_same() {
  P p{1, 2};
  std::memcpy(&p, &p, sizeof p);
  return p.x;
}
// rules: STN-17
// expect: not-stone: operands 'p' and 'p' of the call to 'copy_out' may be the same object
void caller_same() {
  P p{1, 2};
  copy_out(p, p);
}
// rules: STN-17
// expect: not-stone: which holds a pointer (const int *): a byte copy of a pointer
int copy_pointer_field(const R& b) {
  R a;
  std::memcpy(&a, &b, sizeof a);
  return a.n;
}
// rules: STN-17
// expect: not-stone: which is not trivially copyable
int copy_not_trivial(const S& b) {
  S a;
  std::memcpy(&a, &b, sizeof a);
  return a.n;
}
// rules: STN-39
// expect: not-stone: reinterprets a value of type Pad
unsigned long long pun_padded(const Pad& p) {
  unsigned long long u;
  std::memcpy(&u, &p, sizeof u);
  return u;
}
// Om bitarna är 0 eller 1 beror på c: Silvers sak (SLV-11), som static_cast
// till en enum.
// rules: STN-39
// expect: stone: assuming std::memcpy
bool pun_to_bool(unsigned char c) {
  bool b;
  std::memcpy(&b, &c, sizeof b);
  return b;
}
// rules: STN-39
// expect: not-stone: between double and unsigned int of different sizes
unsigned pun_smaller(double d) {
  unsigned u;
  std::memcpy(&u, &d, sizeof u);
  return u;
}
// rules: STN-17
// expect: not-stone: local variable 'q' has type void *
int result_used(const P& b) {
  P a;
  void* q = std::memcpy(&a, &b, sizeof a);
  return q != nullptr ? a.x : 0;
}
// rules: STN-17
// expect: not-stone: reads 'a.x' before writing it
int copy_one_path(bool c, const P& b) {
  P a;
  if (c) std::memcpy(&a, &b, sizeof a);
  return a.x;
}
int g = 1;
// rules: STN-17
// expect: not-stone: memcpy other than between whole objects
int copy_from_global() {
  int a;
  std::memcpy(&a, &g, sizeof a);
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"copy_struct", [] { P b{1, 2}; return copy_struct(b) == 3 ? 0 : 1; }},
    {"copy_nested", [] { Q b{}; b.p.y = 2; return copy_nested(b) == 2 ? 0 : 1; }},
    {"copy_array", [] { return copy_array() == 3 ? 0 : 1; }},
    {"copy_literal", [] { return copy_literal() == 'b' ? 0 : 1; }},
    {"copy_padded", [] { Pad b; b.c = 'x'; b.n = 4; return copy_padded(b) == 4 ? 0 : 1; }},
    {"copy_out", [] { P a{0, 0}; P b{1, 2}; copy_out(a, b); return a.y == 2 ? 0 : 1; }},
    {"nested_local", [] { return nested_local(); }},
    {"move_same", [] { return move_same() == 4 ? 0 : 1; }},
    {"caller_diff", [] { caller_diff(); return 0; }},
    {"float_bits", [] { return float_bits(1.0f) == 0x3f800000u ? 0 : 1; }},
    {"from_bits", [] { return from_bits(0x3ff0000000000000ull) == 1.0 ? 0 : 1; }},
    {"bytes_to_float", [] { return bytes_to_float() == 1.0f ? 0 : 1; }},
    {"copy_uninit", [] { return copy_uninit(); }},
    {"copy_uninit_nested", [] { return copy_uninit_nested(); }},
    {"copy_part", [] { P b{1, 2}; return copy_part(b); }},
    {"copy_one_path", [] { P b{1, 2}; return copy_one_path(false, b); }})
#endif
