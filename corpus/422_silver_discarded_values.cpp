// pork-args: --silver --silver-eva=true --silver-hunt=0 --silver-timeout=10
//
// SLV-108: ett värde som kastas bevisas som andra uttryck, också när Eva
// (Frama-C) svarar först. Frama-C tar annars bort ett uttryck utan sidoeffekt
// (`(void)(w * h);`) innan Eva ser det, och Eva gav silver trots spill eller
// division med noll. Sökpasset är avstängt här, så att Eva och beviset svarar.

#include <iostream>

#include <pork/annotations.hpp>

// rules: SLV-108
// expect: stone: not silver: arithmetic overflow on signed *
void statement(int w, int h) { (void)(w * h); }

// rules: SLV-108
// expect: stone: not silver: division by zero
void cast_to_void(int x) { static_cast<void>(100 / x); }

// Vänsterledet i en kommakedja (bara på satsnivå, STN-18).
// rules: SLV-108
// expect: stone: not silver: division by zero
int comma(int x) {
  int n = 0;
  static_cast<void>(100 / x), ++n;
  return n;
}

// En utskrift (STN-170).
// rules: SLV-108, STN-170
// expect: stone: not silver: arithmetic overflow on signed *
void printed(int w, int h) { std::cout << w * h << '\n'; }

// Kontroller: samma former utan fel.
// rules: SLV-108
// expect: silver
void statement_ok(int w) {
  PORK_PRE(w > 0 && w < 1000);
  (void)(w * w);
}

// rules: SLV-108
// expect: silver
int comma_ok(int x) {
  PORK_PRE(x != 0);
  int n = 0;
  static_cast<void>(100 / x), ++n;
  return n;
}

struct Flags {
  unsigned a : 3;
  unsigned b : 5;
};

// Ett bitfält som kastas.
// rules: SLV-108
// expect: silver
void bit_field(Flags f) { (void)f.b; }
