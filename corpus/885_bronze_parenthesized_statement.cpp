// std-trust: builtin
//
// A statement in parentheses (`(x = y);`, `((x = y));`, `(set(x, y));`)
// is a statement as without them: its flow is seen, and a requirement it
// breaks is an error.

#include <pork/annotations.hpp>

#include <vector>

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

// The value of a return or a declaration in parentheses is no statement of
// its own: the return or the declaration evaluates it once, so clear() is
// not counted twice (no "has no effect" warning).
// rules: BRZ-7
// expect: bronze: assuming std::vector
int cleared_in_return(std::vector<int>& v) {
  PORK_DEPENDS_RESULT();
  return (v.clear(), 0);
}

// rules: BRZ-7
// expect: bronze: assuming std::vector
int cleared_in_declaration(std::vector<int>& v) {
  PORK_DEPENDS_RESULT();
  const int r = (v.clear(), 1);
  return r;
}
