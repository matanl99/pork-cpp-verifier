// pork-args: --silver
// std-trust: builtin
//
// SLV-104: sökpasset (4 varv, också för loopar med känt antal varv) hittar
// ett fel tidigt i en lång loop utan att beviset behöver rulla ut hela loopen.
// Ett fel som först kommer i varv 100 hittar passet inte; då gäller beviset.
// ESBMC har inget sökpass: där tar de två första fallen slut på tid.
#include <pork/annotations.hpp>

// Division med noll i första varvet (d == 0) av en loop med 1000 varv.
// rules: SLV-104
// expect: stone: not silver: division by zero
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
int first_round_of_1000(int d) {
  PORK_PRE(d >= 0 && d < 100);
  int s = 0;
  for (int i = 0; i < 1000; ++i) s += 100 / (d - i % 100);
  return s;
}

// Samma i en loop med 256 varv (känt antal varv, kapas ändå vid 4).
// rules: SLV-104
// expect: stone: not silver: division by zero
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
int first_round_of_256(int d) {
  PORK_PRE(d >= 0 && d < 100);
  int s = 0;
  for (int i = 0; i < 256; ++i) s += 100 / (d - i % 100);
  return s;
}

// Felet först i varv 101 (i == 100), för alla indata: passet hittar det inte,
// beviset gör det.
// rules: SLV-104
// expect: stone: not silver: division by zero
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
int error_in_round_101(int k) {
  PORK_PRE(k >= 0 && k < 10);
  int s = 0;
  for (int i = 0; i < 200; ++i) s += k / (100 - i);
  return s;
}

// Inget fel: passet säger ingenting, beviset ger Silver som förut.
// rules: SLV-104
// expect: silver
int no_error(int k) {
  PORK_PRE(k >= 0 && k < 10);
  int s = 0;
  for (int i = 0; i < 8; ++i) s += k;
  return s;
}
