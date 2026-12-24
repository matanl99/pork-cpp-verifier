// [utility.as.const]: std::as_const(a) is a itself as a const lvalue. Of a
// built-in array it is the same array: a name for the array (STN-191), and
// a call that changes nothing in a (STN-21).

#include <algorithm>
#include <iterator>
#include <utility>

// rules: STN-191
// expect: stone: assuming
bool found(int (&a)[4]) {
  return std::find(std::begin(std::as_const(a)), std::cend(a), 1) != std::cend(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0
bool reversed(int (&a)[4]) {
  return std::find(std::cend(a), std::begin(std::as_const(a)), 1) != std::cend(a);
}
// rules: STN-21
// expect: stone: assuming
int element(int (&a)[4]) { return std::as_const(a)[1]; }
// rules: STN-21
// expect: stone: assuming
int two_arrays(int (&a)[4], int (&b)[4]) { return std::as_const(a)[0] + std::as_const(b)[1]; }
// rules: STN-21
// expect: stone: assuming
int bound(int (&a)[4]) {
  const auto& c = std::as_const(a);
  return c[0];
}
// rules: STN-21
// expect: not-stone: side effect inside expression: =
int next_to_a_write(int (&a)[4]) { return std::as_const(a)[0] + (a[1] = 3); }
