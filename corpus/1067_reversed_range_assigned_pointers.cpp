// STN-191: a local pointer that the function assigns with plain statements
// `p = x;` is followed to the value that reaches the call: the last such
// assignment before it in straight-line code. A write in a branch or a loop
// around the call is not followed (more than one value may reach).

#include <algorithm>
#include <iterator>

// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' from element 3 to element 1
long swapped(const int (&a)[4]) {
  const int* lo = &a[1];
  const int* hi = &a[3];
  lo = &a[3];
  hi = &a[1];
  return std::count(lo, hi, 1);
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' from element 3 to element 1
long assigned_in_the_branch(const int (&a)[4], bool c) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  if (c) {
    lo = &a[3];
    return std::count(lo, hi, 1);
  }
  return 0;
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' from element 3 to element 1
long second_range_reversed(const int (&a)[4]) {
  const int* lo = &a[0];
  const int* hi = &a[2];
  long n = std::count(lo, hi, 1);
  lo = &a[3];
  hi = &a[1];
  return n + std::count(lo, hi, 1);
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' from element 1 to element 0
long copied(const int (&a)[4]) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  lo = hi;
  hi = std::begin(a);
  return std::count(lo, hi, 1);
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' from element 3 to element 1
long read_in_a_declaration(const int (&a)[4]) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  lo = &a[3];
  long n = std::count(lo, hi, 1);
  return n;
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
const int* found_into_the_start(const int (&a)[4]) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  lo = &a[3];
  lo = std::find(lo, hi, 1);
  return lo;
}

// rules: STN-191
// expect: stone: assuming
long forward_again(const int (&a)[4]) {
  const int* lo = &a[3];
  const int* hi = &a[1];
  long n = (lo == hi) ? 1 : 0;
  lo = &a[0];
  hi = &a[2];
  return n + std::count(lo, hi, 1);
}
// rules: STN-191
// expect: stone: assuming
long reused_forward(const int (&a)[4]) {
  const int* lo = &a[0];
  const int* hi = &a[2];
  long n = std::count(lo, hi, 1);
  lo = &a[3];
  hi = &a[4];
  return n + std::count(lo, hi, 1);
}
