// STN-21, [iterator.range]: std::begin(a) and std::end(a) of a built-in
// array give the address of its first element and one past its last; they
// change nothing in a, as std::data(a) does not. A write through what they
// give is the expression's own, as `a[0] = 5`; the function still changes
// a for its callers.

#include <iterator>

// rules: STN-21
// expect: stone: assuming
void first_set(int (&a)[4]) { *std::begin(a) = 5; }
// rules: STN-21
// expect: stone: assuming
void last_set(int (&a)[4]) { *(std::end(a) - 1) = 5; }
// rules: STN-21
// expect: stone: assuming
int first_read(int (&a)[4]) { return *std::begin(a); }
// rules: STN-21
// expect: stone: assuming
void first_from_last(int (&a)[4], int (&b)[4]) { *std::begin(a) = *(std::end(b) - 1); }
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'first_set' modifies its arguments
int still_a_change() {
  int a[4]{};
  return a[0] + (first_set(a), 0);
}
