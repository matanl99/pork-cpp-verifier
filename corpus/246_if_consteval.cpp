// STN-143 / SLV-61: `if consteval` ([stmt.if]). Stone granskar båda grenarna
// (allt i dem ska vara tillåtet). Vid körning tas alltid else-grenen (`if
// consteval`) eller then-grenen (`if !consteval`): Silver översätter och
// bevisar bara den, eftersom UB under konstantevaluering är ett
// kompileringsfel ([expr.const]).
// pork-args: --silver
#include <climits>

// rules: STN-143, SLV-61
// expect: stone: not silver: arithmetic overflow
constexpr int runtime_overflow(int a, int b) {
  if consteval {
    return 0;
  } else {
    return a + b;
  }
}

// rules: STN-143, SLV-61
// expect: stone: not silver: arithmetic overflow
constexpr int negated_overflow(int a, int b) {
  if !consteval {
    return a + b;
  }
  return 0;
}

// Överflödet finns bara i grenen som körs vid kompilering.
// rules: STN-143, SLV-61
// expect: silver
constexpr int compile_time_only(int a, int b) {
  if consteval {
    return a + b;
  } else {
    return a / 2 + b / 2;
  }
}

// rules: STN-143, SLV-61
// expect: silver
constexpr int negated_ok(int a, int b) {
  if !consteval {
    return a / 2 + b / 2;
  } else {
    return a + b;
  }
}

// Utan else: körningen hoppar över grenen.
// rules: STN-143, SLV-61
// expect: silver
constexpr int no_else(int a) {
  int r = a / 2;
  if consteval {
    r = a + INT_MAX;
  }
  return r;
}

// Stone granskar också grenen som bara körs vid kompilering.
int counter = 0;

// rules: STN-143
// expect: not-stone: uses variable 'counter' with static storage
int both_branches_checked(int a) {
  if consteval {
    return counter;
  } else {
    return a / 2;
  }
}

// rules: STN-143, SLV-61
// expect: stone: not silver: arithmetic overflow
int caller(int a, int b) { return runtime_overflow(a, b); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"runtime_overflow", [] { return runtime_overflow(INT_MAX, 1) == 0 ? 0 : 1; }},
    {"negated_overflow", [] { return negated_overflow(INT_MAX, 1) == 0 ? 0 : 1; }},
    {"compile_time_only", [] { return compile_time_only(INT_MAX, INT_MAX) == INT_MAX - 1 ? 0 : 1; }},
    {"negated_ok", [] { return negated_ok(INT_MAX, INT_MAX) == INT_MAX - 1 ? 0 : 1; }},
    {"no_else", [] { return no_else(INT_MAX) == INT_MAX / 2 ? 0 : 1; }},
    {"caller", [] { return caller(INT_MAX, 1) == 0 ? 0 : 1; }})
#endif
