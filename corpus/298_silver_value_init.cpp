// pork-args: --silver
//
// SLV-91: värdeinitiering och standardkonstruktion i C följer C++: `S()` kör
// standardinitierarna (nollor bara för det som saknar initierare), en bas med
// fält ligger först i den platta structen, och ett namnlöst bitfält är bara
// utfyllnad (inget värde i C). Granskning 2026-12-04 (G1, G2, G8).
#include <utility>

struct S {
  int a = 5;
  int b = 0;
};
struct B {
  int a = 1;
};
struct D : B {
  int b = 2;
  // rules: SLV-91
  // expect: silver
  int get() const { return a; }
};
struct Bits {
  int a : 4 = 0;
  int : 4;
  int b = 7;
  int c = 9;
};
struct BU {
  int a = 0;
  // rules: SLV-91
  // expect: silver
  BU() : a(1) {}
  // rules: SLV-91
  // expect: silver
  int get() const { return a; }
};
struct DU : BU {
  int b = 2;
};

// --- S() kör standardinitierarna (G1) ----------------------------------------

// rules: SLV-91
// expect: stone: not silver: division by zero
int value_init_runs_initializers(int) {
  S s = S();
  return 10 / (s.a - 5);
}

// rules: SLV-91
// expect: silver
int value_init_reads_initializer(int) {
  return 10 / S().a;
}

// --- bas med fält (G2) --------------------------------------------------------

// rules: SLV-91
// expect: stone: not silver: division by zero
int base_field_default(int) {
  D d;
  return 10 / (d.get() - 1);
}

// rules: SLV-91
// expect: silver
int derived_field_default(int) {
  D d;
  return 10 / d.b;
}

// rules: SLV-91
// expect: stone: not silver: division by zero
int base_field_value_init(int) {
  D d = D();
  return 10 / (d.get() - 1);
}

// Basens egen standardkonstruktor körs av den implicita: inte översatt än.
// rules: SLV-91
// expect: stone: not silver: cannot translate to C: user-provided constructor of BU (not translated yet)
int base_user_constructor(int) {
  DU d;
  return 10 / (d.get() - 1);
}

// --- namnlöst bitfält (G8) -----------------------------------------------------

// rules: SLV-91
// expect: stone: not silver: division by zero
int unnamed_bit_field(int) {
  std::pair<Bits, int> p;
  return 10 / (p.first.b - 7);
}

// rules: SLV-91
// expect: silver: assuming
int unnamed_bit_field_ok(int) {
  std::pair<Bits, int> p;
  return 10 / (p.first.c - 7);
}

// rules: SLV-91
// expect: silver
int unnamed_bit_field_parameter(Bits b) {
  return b.a < 0 ? 1 : 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"value_init_reads_initializer", [] { return value_init_reads_initializer(0) == 2 ? 0 : 1; }},
    {"derived_field_default", [] { return derived_field_default(0) == 5 ? 0 : 1; }},
    {"unnamed_bit_field_ok", [] { return unnamed_bit_field_ok(0) == 5 ? 0 : 1; }},
    {"unnamed_bit_field_parameter", [] { return unnamed_bit_field_parameter(Bits{}) == 0 ? 0 : 1; }})
#endif
