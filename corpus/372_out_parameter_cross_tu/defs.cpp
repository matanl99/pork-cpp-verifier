// Definitionerna. Att de skriver hela parametern innan de läser den följer
// med som ett faktum till anroparna i callers.cpp (STN-17, P-30).
#include "lib.hpp"

// rules: STN-17
// expect: stone
void set_one(int& out) { out = 1; }
// rules: STN-17
// expect: stone
void fill_all(P& p, int v) {
  p.x = v;
  p.y = v;
}
// rules: STN-17
// expect: stone
void fill_half(P& p, int v) { p.x = v; }
