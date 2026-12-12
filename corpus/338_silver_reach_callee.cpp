// SLV-52 för anropade funktioner (2026-12-05): satserna i en funktion vars
// kropp ingår i anroparens bevis ska också nås, när modellen begränsar
// anroparens indata. Förut räknades bara anroparens egna satser, så
// `100 / helper(v)` var silver fast helper ger 0 för fler än 20 element.
// pork-args: --silver --no-warnings
#include <string>
#include <vector>

// rules: SLV-52
// expect: stone: not silver: line 13 is never reached in the proof
int helper(const std::vector<int>& v) {
  if (v.size() > 20) {
    return 0;
  }
  return 2;
}

// rules: SLV-52
// expect: stone: not silver: line 13 of 'helper' is never reached in the proof of this caller
int via_helper(const std::vector<int>& v) { return 100 / helper(v); }

// Den anropade är själv silver (n har ingen gräns), men anroparens indata har det.
// rules: SLV-52
// expect: silver
int by_count(unsigned long n) {
  if (n > 20) return 0;
  return 2;
}

// rules: SLV-52
// expect: stone: not silver: line 26 of 'by_count' is never reached in the proof of this caller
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
// expect: stone: not silver: line 13 of 'helper' is never reached in the proof of this caller
int outer(const std::vector<int>& v) { return helper(v) + 1; }
// rules: SLV-52
// expect: stone: not silver: line 13 of 'helper' is never reached in the proof of this caller
int via_outer(const std::vector<int>& v) { return 100 / outer(v); }

// The called function's statements are reached for every input: silver,
// also when the random runs (SLV-88) answer the reach question.
// rules: SLV-52, SLV-88
// expect: silver
bool is_three(unsigned long n) {
  const bool x = n == 3;
  return x;
}
// rules: SLV-52, SLV-88
// expect: silver: assuming
bool string_size(const std::string& s) { return is_three(s.size()); }
// rules: SLV-52, SLV-88
// expect: silver: assuming
bool vector_size(const std::vector<int>& v) { return is_three(v.size()); }

// A branch on a constant one level up: `edge` never calls `left_edge`, for
// any input. That is dead code in `edge` (its own proof covers every input),
// not a bound of the model, so the caller is not failed for it.
constexpr int kDirection = 1;
// rules: SLV-52
// expect: silver
int left_edge() { return 7; }
// rules: SLV-52
// expect: silver
int right_edge() { return 9; }
// rules: SLV-52, SLV-70
// expect: silver
int edge() { return kDirection > 0 ? right_edge() : left_edge(); }
// rules: SLV-52
// expect: silver: assuming
int edge_of_vector(const std::vector<int>& v) { return v.empty() ? 0 : edge(); }

// The caller itself calls `left_edge` in a branch that needs more elements
// than the model has: a bound, so the caller still fails.
// rules: SLV-52
// expect: stone: not silver: line 76 of 'left_edge' is never reached in the proof of this caller
int left_when_long(const std::vector<int>& v) { return v.size() > 20 ? left_edge() : edge(); }

// The function between them has bounded inputs of its own: its proof does
// not cover every input, so nothing is excused.
// rules: SLV-52
// expect: stone: not silver: line 76 of 'left_edge' is never reached in the proof of this caller
int edge_by_size(const std::vector<int>& v) { return v.size() > 20 ? left_edge() : right_edge(); }
// rules: SLV-52
// expect: stone: not silver: line 76 of 'left_edge' is never reached in the proof of this caller
int via_edge_by_size(const std::vector<int>& v) { return edge_by_size(v); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fixed", [] { return fixed() == 50 ? 0 : 1; }},
    {"own_vector", [] { return own_vector() == 50 ? 0 : 1; }})
#endif
