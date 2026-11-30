// pork definierar PORK_ANALYSIS. Kod som ett villkor på makrot hoppar över ser
// kompilatorn men inte analysen: en definition kan döljas medan deklarationen
// syns, och då skulle trust-filen gälla för en funktion med kropp. När
// projektkod döljs så gäller trust-filen inte för funktioner som deklareras i
// projektet (STN-128). std och andra systemheaders påverkas inte, och inte
// heller funktioner som inte anropar något betrott i projektet.
#include <cstdlib>

int ext(int& a);

// rules: STN-128
// expect: not-stone: calls 'ext', declared in the project, while code is hidden from the analysis with PORK_ANALYSIS
int calls_hidden(int& x) { return ext(x); }

// rules: STN-128
// expect: stone
int pure(const int x) { return x + 1; }

// rules: STN-128
// expect: stone: assuming std::abs
int library(const int x) { return std::abs(x); }

#ifndef PORK_ANALYSIS
int ext(int& a) {
  a = 2;
  return a;
}
#endif
