// SLV-52 för anropade funktioner (2026-12-05): satserna i en funktion vars
// kropp ingår i anroparens bevis ska också nås, när modellen begränsar
// anroparens indata. Förut räknades bara anroparens egna satser, så
// `100 / helper(v)` var silver fast helper ger 0 för fler än 20 element.
// pork-args: --silver --no-warnings
#include <string>
#include <vector>

// The branch needs more than --vector-bound elements; model B (SLV-130),
// where the vector has any size, reaches it.
// rules: SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int helper(const std::vector<int>& v) {
  if (v.size() > 20) {
    return 0;
  }
  return 2;
}

// rules: SLV-52, SLV-130
// expect: stone: not silver: division by zero in 100 / helper(...) at 338_silver_reach_callee.cpp:23
// expect[esbmc]: stone: not silver: division by zero at 338_silver_reach_callee.cpp:
int via_helper(const std::vector<int>& v) { return 100 / helper(v); }

// Den anropade är själv silver (n har ingen gräns), men anroparens indata har det.
// rules: SLV-52
// expect: silver
int by_count(unsigned long n) {
  if (n > 20) return 0;
  return 2;
}

// rules: SLV-52, SLV-130
// expect: stone: not silver: division by zero in 100 / by_count(...) at 338_silver_reach_callee.cpp:36
// expect[esbmc]: stone: not silver: division by zero at 338_silver_reach_callee.cpp:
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
  // analyzer: core.DivideZero: the analyzer does not follow the size of v; with 3 elements helper gives 2
  return 100 / helper(v);
}

// Två nivåer.
// rules: SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int outer(const std::vector<int>& v) { return helper(v) + 1; }
// rules: SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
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
// than model A has: model B (SLV-130) reaches it.
// rules: SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int left_when_long(const std::vector<int>& v) { return v.size() > 20 ? left_edge() : edge(); }

// The function between them has bounded inputs of its own: its proof does
// not cover every input, so nothing is excused in model A; model B
// (SLV-130) reaches the branch.
// rules: SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int edge_by_size(const std::vector<int>& v) { return v.size() > 20 ? left_edge() : right_edge(); }
// rules: SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int via_edge_by_size(const std::vector<int>& v) { return edge_by_size(v); }

// A std::string keeps the bound of model A (SLV-130): the lines that need
// more than --vector-bound characters are never reached.
// rules: SLV-52
// expect: stone: not silver: line 114 is never reached in the proof
int helper_text(const std::string& s) {
  if (s.size() > 20) {
    return 0;
  }
  return 2;
}
// rules: SLV-52
// expect: stone: not silver: line 114 of 'helper_text' is never reached in the proof of this caller
int via_helper_text(const std::string& s) { return 100 / helper_text(s); }
// rules: SLV-52
// expect: stone: not silver: line 81 of 'left_edge' is never reached in the proof of this caller
int left_when_long_text(const std::string& s) { return s.size() > 20 ? left_edge() : edge(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fixed", [] { return fixed() == 50 ? 0 : 1; }},
    {"own_vector", [] { return own_vector() == 50 ? 0 : 1; }})
#endif
