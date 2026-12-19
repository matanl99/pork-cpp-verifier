// A call that may throw is an exit of the caller (BRZ-2): an output not yet
// written there keeps its entry value. A noexcept function ends the program
// instead (std::terminate), so a call of one, and a throw in one, is no exit
// a caller sees.

#include <pork/annotations.hpp>
#include <stdexcept>

struct Pair {
  int first;
  int second;
};

// rules: STN-83
// expect: stone: assuming throws std::out_of_range
int checked(int x) {
  if (x > 1000) throw std::out_of_range("x");
  return x;
}

// rules: STN-83
// expect: stone: assuming throws std::out_of_range
int widened(short x) noexcept { return checked(x); }

// rules: BRZ-2, BRZ-6
// expect: stone: not bronze: p.first depends on p.first, which PORK_DEPENDS does not allow
// expect-violation
void written_after_a_call_that_may_throw(Pair& p, int x, int y) {
  PORK_DEPENDS(p.first, x);
  PORK_DEPENDS(p.second, x, y);
  const int c = checked(x);
  p.first = x;
  p.second = c + y;
}

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
void after_a_noexcept_call(Pair& p, short x, int y) {
  PORK_DEPENDS(p.first, x);
  PORK_DEPENDS(p.second, x, y);
  const int c = widened(x);
  p.first = x;
  p.second = c + y;
}

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
void noexcept_itself(Pair& p, int x, int y) noexcept {
  PORK_DEPENDS(p.first, x);
  PORK_DEPENDS(p.second, x, y);
  const int c = checked(x);
  p.first = x;
  p.second = c + y;
}
