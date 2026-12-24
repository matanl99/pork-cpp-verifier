// STN-191: a reversed range of one array is rejected also when its bounds
// are local pointers initialised with positions and only read after that:
// their values at the call are the positions they were given. A variable
// that is assigned, stepped or bound to a reference is not followed.

#include <algorithm>
#include <iterator>

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0: the end lies before the start
bool end_then_begin(const int (&a)[4]) {
  const int* e = std::end(a);
  const int* b = std::begin(a);
  return std::find(e, b, 1) != b;
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1: the end lies before the start
bool high_then_low(const int (&a)[4]) {
  const int* hi = &a[3];
  const int* lo = &a[1];
  return std::find(hi, lo, 1) != lo;
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1: the end lies before the start
bool stepped_by_next(const int (&a)[4]) {
  const int* lo = &a[1];
  const int* hi = std::next(lo, 2);
  return std::find(hi, lo, 1) != lo;
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0: the end lies before the start
bool writable(int (&a)[4]) {
  int* e = std::end(a);
  int* b = std::begin(a);
  std::fill(b, e, 0);
  return std::find(e, b, 1) != b;
}

// rules: STN-191
// expect: stone: assuming
bool low_then_high(const int (&a)[4]) {
  const int* hi = &a[3];
  const int* lo = &a[1];
  return std::find(lo, hi, 1) != hi;
}
// rules: STN-191
// expect: stone: assuming
bool next_forward(const int (&a)[4]) {
  const int* lo = &a[1];
  const int* hi = std::next(lo, 2);
  return std::find(lo, hi, 1) != hi;
}
