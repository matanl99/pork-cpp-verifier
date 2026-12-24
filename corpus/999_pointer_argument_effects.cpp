// STN-21: a pointer argument to a non-const object may be written through,
// as a reference argument: the call modifies its arguments. In a
// contract or an assert, which the built program does not run, and next
// to another call with a side effect, it is rejected.

#include <cassert>
#include <pork/annotations.hpp>

// rules: STN-21
// expect: stone: requires non-null 'p'
int bump(int* p) {
  *p = 1;
  return 1;
}
// rules: STN-21
// expect: stone: requires non-null 'p'
int peek(const int* p) { return *p; }

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'bump' modifies its arguments
int in_precondition(int* p) {
  PORK_PRE(bump(p) == 1);
  return 10 / *p;
}
// rules: STN-21
// expect: not-stone: calls non-stone 'in_precondition'
int caller() {
  int z = 0;
  return in_precondition(&z);
}
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'bump' modifies its arguments
int in_assert(int* p) {
  assert(bump(p) == 1);
  return 10 / *p;
}
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression: 'bump' and 'bump'
int twice(int* p) { return bump(p) + bump(p); }
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'bump' modifies its arguments
int read_next_to(int* p) { return *p + bump(p); }

// One call with a side effect next to values, a const pointer, a call as
// a statement: as before.
// rules: STN-21
// expect: stone: requires non-null 'p'
int next_to_value(int* p, int q) { return q + bump(p); }
// rules: STN-21
// expect: stone: requires non-null 'p'
int reads_only(const int* p, int q) { return q + peek(p) + peek(p); }
// rules: STN-21
// expect: stone: requires non-null 'p'
int as_statement(int* p) {
  PORK_PRE(peek(p) >= 0);
  int r = bump(p);
  return r;
}
