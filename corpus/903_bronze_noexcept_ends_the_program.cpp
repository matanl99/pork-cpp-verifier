// In a noexcept function a throw ends the program (std::terminate), as a
// broken PORK_PRE does: nothing after it runs, so a later write does not
// depend on what decided that it did not happen (BRZ-2). Outside noexcept,
// and for a branch that is no throw, the condition stays.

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

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
void guarded(Pair& p, int x, int y) noexcept {
  PORK_DEPENDS(p.first, y);
  PORK_DEPENDS(p.second, x, y);
  if (x > 5) throw std::out_of_range("x");
  p.first = y;
  p.second = x + y;
}

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
void after_a_call(Pair& p, int x, int y) noexcept {
  PORK_DEPENDS(p.first, y);
  PORK_DEPENDS(p.second, x, y);
  const int c = checked(x);
  p.first = y;
  p.second = c + y;
}

// rules: BRZ-2, BRZ-6
// expect: stone: not bronze: p.first depends on p.first, which PORK_DEPENDS does not allow
// expect-violation
void may_leave(Pair& p, int x, int y) {
  PORK_DEPENDS(p.first, y);
  PORK_DEPENDS(p.second, x, y);
  if (x > 5) throw std::out_of_range("x");
  p.first = y;
  p.second = x + y;
}

// rules: BRZ-2, BRZ-6
// expect: stone: not bronze: p.first depends on x, which PORK_DEPENDS does not allow
// expect-violation
void a_branch(Pair& p, int x, int y) noexcept {
  PORK_DEPENDS(p.first, y);
  if (x > 5) p.first = y;
  else p.first = 0;
}
