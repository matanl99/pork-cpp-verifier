// pork-args: --silver
//
// SLV-43, STN-220: a throw-expression branch of ?: is a run-time error, as a
// throw statement: the proof shows it is not reached.

#include <pork/annotations.hpp>
#include <stdexcept>

// rules: SLV-43, STN-220
// expect: silver
int checked_next(int a) {
  PORK_PRE(a > 0 && a < 1000);
  return a > 0 ? a + 1 : throw std::out_of_range("not positive");
}

// rules: SLV-43, STN-220
// expect: stone: not silver (error): throw std::out_of_range is reachable
int unchecked_next(int a) {
  PORK_PRE(a > -5 && a < 1000);
  return a > 0 ? a + 1 : throw std::out_of_range("not positive");
}

// rules: SLV-43, STN-220
// expect: stone: not silver (not supported yet): Silver does not handle throw-expression in a ?: used as a place
void set_positive(int& x, int a) {
  (a > 0 ? x : throw std::out_of_range("not positive")) = 1;
}
