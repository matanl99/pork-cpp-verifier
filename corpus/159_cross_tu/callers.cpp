// Calls of functions in another unit: the call has the summary the loan
// model derived from the body in that unit (STN-62, STN-89).
#include "lib.hpp"

// Reading through const& changes nothing.
// rules: STN-62
// expect: stone: assuming
int read_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  int s = sum(v);
  return r + s;
}

// rules: STN-62
// expect: stone: assuming
int at0_then_sum(const std::vector<int>& v) {
  const int& r = at0(v);
  return r + sum(v);
}

// rules: STN-62
// expect: not-stone: changes 'v' while 'r' borrows 'v[*]' and is used later
int at0_then_push(std::vector<int>& v) {
  const int& r = at0(v);
  v.push_back(1);
  return r;
}

// grow reallocates.
// rules: STN-62
// expect: not-stone: changes 'v' while 'r' borrows 'v[*]' and is used later
int grow_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  grow(v);
  return r;
}

// touch writes only elements, as in defs.cpp.
// rules: STN-62
// expect: stone: assuming
int touch_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  touch(v);
  return r;
}

// rules: STN-89
// expect: not-stone: loans: passes 'b.p', which may be empty, to 'Box::get', which assumes it is not (line 51)
int after_drop(Box& b) {
  b.drop();
  return b.get();
}

// fill fills, as in defs.cpp.
// rules: STN-89
// expect: stone: assuming
int after_fill(Box& b) {
  b.drop();
  b.fill();
  return b.get();
}

// rules: STN-89
// expect: not-stone: loans: passes 'b.p', which may be empty, to 'Box::get', which assumes it is not (line 67)
int fresh() {
  Box b;
  return b.get();
}

// first_of borrows only its first argument.
// rules: STN-62
// expect: stone: assuming
int grow_other(std::vector<int>& a, std::vector<int>& b) {
  const int& r = first_of(a, b);
  b.push_back(1);
  return r;
}

// rules: STN-62
// expect: not-stone: loans: changes 'a' while 'r' borrows 'a[*]' and is used later
int grow_first(std::vector<int>& a, std::vector<int>& b) {
  const int& r = first_of(a, b);
  a.push_back(1);
  return r;
}

// add_to writes x and reads y: the same object for both is rejected (G3).
// rules: STN-62
// expect: not-stone: loans: operands
void add_self(std::vector<int>& v) { add_to(v[0], v[0]); }

// touch_unchecked is rejected in its unit: the call keeps the default.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int unchecked_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  touch_unchecked(v);
  return r;
}

// The summary of an explicitly instantiated template (STN-62).
// rules: STN-62
// expect: stone: assuming
int touch_each_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  touch_each(v);
  return r;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int grow_each_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  grow_each(v);
  return r;
}

// Through two units: touch_twice in mid.cpp calls touch in defs.cpp.
// rules: STN-62
// expect: stone: assuming
int touch_twice_while_borrowed(std::vector<int>& v) {
  int& r = v[0];
  touch_twice(v);
  return r;
}
