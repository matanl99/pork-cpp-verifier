// SLV-63: i `if constexpr` finns bara den valda grenen vid körning
// ([stmt.if]): den bortvalda grenen översätts inte och räknas inte som död kod
// (SLV-52). Den valda grenen bevisas som vanligt.
// pork-args: --silver
#include <climits>

// rules: SLV-63, SLV-52
// expect: silver
int discarded_else(int a, int b) {
  if constexpr (sizeof(int) == 4) {
    return a / 2 + b / 2;
  } else {
    return a + b;
  }
}

// rules: SLV-63
// expect: stone: not silver: arithmetic overflow
int chosen_overflows(int a, int b) {
  if constexpr (sizeof(int) == 4) {
    return a + b;
  } else {
    return 0;
  }
}

// Utan else: villkoret är falskt, grenen finns inte.
// rules: SLV-63, SLV-52
// expect: silver
int discarded_then(int a) {
  int r = a / 2;
  if constexpr (sizeof(int) == 2) {
    r = a + INT_MAX;
  }
  return r;
}

// I en mall: varje instans har sin gren.
template <typename T>
// rules: SLV-63, SLV-52
// expect: silver
T halve(T a) {
  if constexpr (sizeof(T) == 1) {
    return static_cast<T>(a + 1);
  } else {
    return static_cast<T>(a / 2);
  }
}

// rules: SLV-63
// expect: silver
int use_halve(int a) { return halve(a); }

// Ett vanligt if med ett konstant villkor: grenen är död kod (SLV-52).
// rules: SLV-63, SLV-52
// expect: stone: not silver: line 61 is never reached
int plain_if(int a, int b) {
  if (sizeof(int) == 4) {
    return a / 2 + b / 2;
  } else {
    return a + b;
  }
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"discarded_else", [] { return discarded_else(INT_MAX, INT_MAX) == INT_MAX - 1 ? 0 : 1; }},
    {"chosen_overflows", [] { return chosen_overflows(INT_MAX, 1) == 0 ? 0 : 1; }},
    {"discarded_then", [] { return discarded_then(INT_MAX) == INT_MAX / 2 ? 0 : 1; }},
    {"use_halve", [] { return use_halve(8) == 4 ? 0 : 1; }},
    {"plain_if", [] { return plain_if(4, 4) == 4 ? 0 : 1; }})
#endif
