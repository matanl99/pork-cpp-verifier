// SLV-52 för anropade funktioner (2026-12-05): satserna i en funktion vars
// kropp ingår i anroparens bevis ska också nås, när modellen begränsar
// anroparens indata. Förut räknades bara anroparens egna satser, så
// `100 / helper(v)` var silver fast helper ger 0 för fler än 20 element.
// pork-args: --silver --no-warnings
#include <vector>

// rules: SLV-52
// expect: stone: not silver: line 12 is never reached in the proof
int helper(const std::vector<int>& v) {
  if (v.size() > 20) {
    return 0;
  }
  return 2;
}

// rules: SLV-52
// expect: stone: not silver: line 12 of 'helper' is never reached in the proof of this caller
int via_helper(const std::vector<int>& v) { return 100 / helper(v); }

// Den anropade är själv silver (n har ingen gräns), men anroparens indata har det.
// rules: SLV-52
// expect: silver
int by_count(unsigned long n) {
  if (n > 20) return 0;
  return 2;
}

// rules: SLV-52
// expect: stone: not silver: line 25 of 'by_count' is never reached in the proof of this caller
int via_count(const std::vector<int>& v) { return 100 / by_count(v.size()); }

// Utan gränser på indata täcker beviset allt: grenen nås aldrig härifrån.
// rules: SLV-52
// expect: silver
int fixed() { return 100 / by_count(3); }

// En egen vektor med kända element är inga indata.
// rules: SLV-52
// expect: silver: assuming
int own_vector() {
  std::vector<int> v{1, 2, 3};
  return 100 / helper(v);
}

// Två nivåer.
// rules: SLV-52
// expect: stone: not silver: line 12 of 'helper' is never reached in the proof of this caller
int outer(const std::vector<int>& v) { return helper(v) + 1; }
// rules: SLV-52
// expect: stone: not silver: line 12 of 'helper' is never reached in the proof of this caller
int via_outer(const std::vector<int>& v) { return 100 / outer(v); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fixed", [] { return fixed() == 50 ? 0 : 1; }},
    {"own_vector", [] { return own_vector() == 50 ? 0 : 1; }})
#endif
