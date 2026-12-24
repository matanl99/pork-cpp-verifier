// STN-191: a bound of a range may be chosen at run time by a conditional
// (`c ? &a[3] : &a[0]`): each arm is a position it may have, and when one of
// them makes the range of one array reversed, that run of the call is
// undefined. A local pointer is followed through any number of copies.

#include <algorithm>
#include <iterator>

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 3 to element 1
bool chosen_start(const int (&a)[4], bool c) { return std::find(c ? &a[3] : &a[0], &a[1], 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 3 to element 1
bool chosen_variable(const int (&a)[4], bool c) {
  const int* x = c ? &a[3] : &a[0];
  return std::find(x, &a[1], 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 2 to element 1
bool chosen_end(const int (&a)[4], bool c) { return std::find(&a[2], c ? std::end(a) : &a[1], 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 3 to element 1
bool chosen_then_stepped(const int (&a)[4], bool c) {
  return std::find(std::next(c ? &a[1] : &a[0], 2), &a[1], 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool long_copy_chain(const int (&a)[4]) {
  const int* p0 = &a[3];
  const int* p1 = p0;
  const int* p2 = p1;
  const int* p3 = p2;
  const int* p4 = p3;
  const int* p5 = p4;
  const int* p6 = p5;
  return std::find(p6, &a[0], 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 3 to element 1
bool many_arms(const int (&a)[4], int c) {
  return std::find(c == 0    ? &a[3]
                   : c == 1  ? &a[3]
                   : c == 2  ? &a[3]
                   : c == 3  ? &a[3]
                   : c == 4  ? &a[3]
                   : c == 5  ? &a[3]
                   : c == 6  ? &a[3]
                   : c == 7  ? &a[3]
                   : c == 8  ? &a[3]
                   : c == 9  ? &a[3]
                   : c == 10 ? &a[3]
                   : c == 11 ? &a[3]
                   : c == 12 ? &a[3]
                   : c == 13 ? &a[3]
                   : c == 14 ? &a[3]
                   : c == 15 ? &a[3]
                   : c == 16 ? &a[3]
                             : &a[3],
                   &a[1], 1) != std::end(a);
}
// The arms of each bound are taken one by one: with the same c this range
// is never reversed, but it is rejected (precision).
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' that may run from element 2 to element 1
bool same_choice(const int (&a)[4], bool c) {
  return std::find(c ? &a[0] : &a[2], c ? &a[1] : &a[3], 1) != std::end(a);
}

// rules: STN-191
// expect: stone: assuming
bool chosen_forward(const int (&a)[4], bool c) { return std::find(c ? &a[1] : &a[0], &a[2], 1) != std::end(a); }
// rules: STN-191
// expect: stone: assuming
bool forward_copy_chain(const int (&a)[4]) {
  const int* p0 = &a[0];
  const int* p1 = p0;
  const int* p2 = p1;
  const int* p3 = p2;
  const int* p4 = p3;
  const int* p5 = p4;
  return std::find(p5, &a[3], 1) != std::end(a);
}
