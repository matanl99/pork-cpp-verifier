// pork-args: --silver
//
// SLV-92: en bas utan fält bidrar inget till C-structen, men dess konstruktor
// kan ha förvillkor och kod. Bara en trivial eller implicit
// standardkonstruktor hoppas över; annars översätts konstruktorn inte (än).
// Granskning 2026-12-04 (G4).
#include <pork/annotations.hpp>

struct Empty {
  // rules: SLV-92
  // expect: silver
  explicit Empty(int x) { PORK_PRE(x > 0); }
};
struct Child : Empty {
  int n = 0;
  // rules: SLV-92
  // expect: stone: not silver: cannot translate to C: constructor of the base class Empty (not translated yet)
  explicit Child(int x) : Empty(x) { n = x; }
};

// rules: SLV-92
// expect: stone: not silver: cannot translate 'Child::Child' to C: constructor of the base class Empty (not translated yet)
int base_precondition(int) {
  Child c(-1);
  return c.n;
}

struct Tag {};
struct Tagged : Tag {
  int n = 0;
  // rules: SLV-92
  // expect: silver
  explicit Tagged(int x) : Tag() { n = x; }
};

// rules: SLV-92
// expect: silver
int trivial_base(int x) {
  Tagged t(x);
  return t.n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"trivial_base", [] { return trivial_base(3) == 3 ? 0 : 1; }})
#endif
