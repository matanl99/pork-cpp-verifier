// pork-args: --silver --silver-solver=cadical --silver-conflicts=1
// rules: SLV-90
//
// SLV-90: --silver-conflicts=N, högst N konflikter per anrop till cadical.
// En funktion som lösaren inte avgör inom gränsen får inget svar; ett fynd
// som lösaren når före gränsen redovisas som vanligt; en funktion som inte
// kräver någon sökning bevisas.

#include <array>

// rules: SLV-90
// expect: stone: not silver: prover failed: solver gave up after 1 conflicts (raise --silver-conflicts)
double horner(const std::array<double, 6>& c, double x) {
  double r = 0.0;
  for (double k : c) r = r * x + k;
  return r;
}

// rules: SLV-90
// expect: stone: not silver: arithmetic overflow on signed + in a + b
int add(int a, int b) { return a + b; }

// rules: SLV-90
// expect: silver
int half(int a) { return a / 2; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"horner", [] { return horner({1, 2, 3, 4, 5, 6}, 0.5) > 0 ? 0 : 1; }},
               {"add", [] { return add(1, 2) == 3 ? 0 : 1; }},
               {"half", [] { return half(4) == 2 ? 0 : 1; }})
#endif
