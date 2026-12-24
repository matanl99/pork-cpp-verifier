// STN-191: a local pointer bound that is assigned in a branch, a loop or a
// switch has, at the read, the values of every assignment (or the
// declaration) that may reach it in the function's CFG. When one of them
// makes the range of one array reversed, that run of the call is undefined.
// Each bound is taken on its own (`pair_in_branch` is never reversed but is
// rejected: precision).

#include <algorithm>

// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' that may run from element 3 to element 1
long assigned_in_branch(const int (&a)[4], bool c) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  if (c) lo = &a[3];
  return std::count(lo, hi, 1);
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' that may run from element 3 to element 1
long assigned_after_in_loop(const int (&a)[4]) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  long n = 0;
  for (int i = 0; i < 2; ++i) {
    n += std::count(lo, hi, 1);
    lo = &a[3];
  }
  return n;
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' that may run from element 3 to element 1
long jumped_past(const int (&a)[4], int x) {
  const int* lo = &a[3];
  const int* hi = &a[1];
  switch (x) {
    case 0:
      lo = &a[0];
      [[fallthrough]];
    case 1:
      return std::count(lo, hi, 1);
    default:
      return 0;
  }
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' that may run from element 3 to element 1
long assigned_in_else(const int (&a)[4], bool c) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  if (c)
    hi = &a[2];
  else
    lo = &a[3];
  return std::count(lo, hi, 1);
}
// rules: STN-191
// expect: not-stone: calls std::count with a range of 'a' that may run from element 2 to element 1
long pair_in_branch(const int (&a)[4], bool c) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  if (c) {
    lo = &a[2];
    hi = &a[3];
  }
  return std::count(lo, hi, 1);
}

// rules: STN-191
// expect: stone: assuming
long forward_in_branch(const int (&a)[4], bool c) {
  const int* lo = &a[0];
  const int* hi = &a[3];
  if (c) lo = &a[2];
  return std::count(lo, hi, 1);
}
// rules: STN-191
// expect: stone: assuming
long reassigned_after(const int (&a)[4], bool c) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  if (c) lo = &a[1];
  long n = std::count(lo, hi, 1);
  lo = &a[3];
  hi = &a[3];
  return n + std::count(lo, hi, 1);
}
// rules: STN-191
// expect: stone: assuming
long forward_case(const int (&a)[4], int x) {
  const int* lo = &a[0];
  const int* hi = &a[1];
  switch (x) {
    case 0:
      lo = &a[1];
      [[fallthrough]];
    case 1:
      return std::count(lo, hi, 1);
    default:
      return 0;
  }
}
