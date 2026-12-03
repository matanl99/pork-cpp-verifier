// SLV-66: bitfält i Silver. Ett bitfält med bredd w <= int:s bredd blir i C
// `int`/`unsigned int`/`_Bool` med samma bredd och tecken; befordran är då
// densamma (C 6.3.1.1, [conv.prom]/5): till int om int rymmer alla värden.
// pork-args: --silver
#include <pork/annotations.hpp>

struct Packed {
  unsigned lo : 16;
  unsigned hi : 16;
  int delta : 8;
  bool on : 1;
  unsigned : 4;
  unsigned long small : 20;
};

// 16 bitar befordras till int: 65535 * 65535 svämmar över.
// rules: SLV-66
// expect: stone: not silver: arithmetic overflow
int product(const Packed& p) { return p.lo * p.hi; }

// rules: SLV-66
// expect: silver
int product_ok(const Packed& p) {
  PORK_PRE(p.lo < 1000 && p.hi < 1000);
  return p.lo * p.hi;
}

// Ett signerat bitfält på 8 bitar ligger i [-128, 127].
// rules: SLV-66
// expect: silver
int scaled(const Packed& p) {
  PORK_POST(int r, r >= -128 * 1000 && r <= 127 * 1000);
  return p.delta * 1000;
}

// unsigned long : 20 befordras till int (int rymmer alla värden).
// rules: SLV-66
// expect: silver
int small_sum(const Packed& p) {
  PORK_POST(int r, r < (1 << 21));
  return p.small + p.small;
}

// Tilldelning till ett osignerat bitfält slår om modulo 2^16.
// rules: SLV-66
// expect: silver
unsigned wraps(Packed p) {
  PORK_POST(unsigned r, r == 0u);
  p.lo = 65535u;
  ++p.lo;
  return p.lo;
}

// rules: SLV-66
// expect: silver
int flag(const Packed& p) {
  const int table[2] = {5, 6};
  return table[p.on];
}

// rules: SLV-66
// expect: silver
unsigned read(const unsigned& x) { return x; }

// Ett bitfält till const T&: C++ binder en temporär.
// rules: SLV-66
// expect: silver
unsigned via_ref(const Packed& p) { return read(p.lo) + read(p.hi); }

// rules: SLV-66
// expect: silver
unsigned copy_struct(const Packed& p) {
  PORK_POST(unsigned r, r == p.lo);
  Packed q = p;
  q.hi = 0u;
  return q.lo + q.hi;
}

// Bredare än int: avvisas.
struct Wide {
  unsigned long long big : 40;
};

// rules: SLV-66
// expect: stone: not silver: cannot translate to C: bit-field 'big' of type unsigned long long and width 40
unsigned long long wide(const Wide& w) { return w.big; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"product", [] { Packed p{}; p.lo = 65535u; p.hi = 65535u; return product(p) == 0 ? 0 : 1; }},
    {"product_ok", [] { Packed p{}; p.lo = 10u; p.hi = 20u; return product_ok(p) == 200 ? 0 : 1; }},
    {"scaled", [] { Packed p{}; p.delta = -128; return scaled(p) == -128000 ? 0 : 1; }},
    {"small_sum", [] { Packed p{}; p.small = 1048575ul; return small_sum(p) == 2097150 ? 0 : 1; }},
    {"wraps", [] { Packed p{}; return wraps(p) == 0u ? 0 : 1; }},
    {"flag", [] { Packed p{}; p.on = true; return flag(p) == 6 ? 0 : 1; }},
    {"via_ref", [] { Packed p{}; p.lo = 1u; p.hi = 2u; return via_ref(p) == 3u ? 0 : 1; }},
    {"copy_struct", [] { Packed p{}; p.lo = 7u; p.hi = 9u; return copy_struct(p) == 7u ? 0 : 1; }},
    {"wide", [] { Wide w{}; w.big = 5ull; return wide(w) == 5ull ? 0 : 1; }})
#endif
