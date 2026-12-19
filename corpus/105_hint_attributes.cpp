// pork-args: --silver
//
// Satsattribut som bara är tips till kompilatorn (STN-13): [[likely]],
// [[unlikely]] och [[fallthrough]] ändrar inte vad programmet gör.
// [[assume(c)]] is undefined when c is false: Silver proves it (STN-221).

#include <pork/annotations.hpp>

// rules: STN-13
// expect: silver
int hints(int x) {
  PORK_DEPENDS_RESULT(x);
  if (x == 0) [[unlikely]] {
    return 1;
  }
  switch (x) {
    case 1: [[likely]] return 2;
    case 2:
      x = 3;
      [[fallthrough]];
    default:
      return x;
  }
}

// rules: STN-13, STN-221, SLV-33
// expect: stone: not silver (error): assumption 'x > 0'
int assumes(int x) {
  [[assume(x > 0)]];
  return 100 / x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"hints", [] { return hints(0) == 1 && hints(1) == 2 && hints(2) == 3 && hints(5) == 5 ? 0 : 1; }})
#endif
