// A statement in parentheses (`(x = y);`, `((x = y));`, `(set(x, y));`)
// is a statement as without them: its flow is seen, and a requirement it
// breaks is an error.

#include <pork/annotations.hpp>

// rules: STN-1
// expect: stone
void set(int& a, int b) { a = b; }

// rules: BRZ-6
// expect: stone: not bronze: x depends on y, which PORK_DEPENDS does not allow
// expect-violation
void grouped(int& x, int y) {
  PORK_DEPENDS(x, x);
  (x = y);
}

// rules: BRZ-6
// expect: stone: not bronze: x depends on y, which PORK_DEPENDS does not allow
// expect-violation
void grouped_twice(int& x, int y) {
  PORK_DEPENDS(x, x);
  ((x = y));
}

// rules: BRZ-6
// expect: stone: not bronze: x depends on y, which PORK_DEPENDS does not allow
// expect-violation
void grouped_call(int& x, int y) {
  PORK_DEPENDS(x, x);
  (set(x, y));
}

// rules: BRZ-2
// expect: bronze
void grouped_allowed(int& x, int y) {
  PORK_DEPENDS(x, y);
  ((x = y));
}
