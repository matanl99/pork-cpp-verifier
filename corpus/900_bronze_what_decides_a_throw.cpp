// A write after a call that may throw depends on what decides whether the
// call throws (BRZ-2), translated to the caller's arguments: the fields the
// callee's throw depends on, not every field of the argument.

#include <pork/annotations.hpp>
#include <stdexcept>

struct Reading {
  int value;
  int offset;
  int limit;
};

// rules: STN-83
// expect: stone: assuming throws std::out_of_range
int bounded(int x) {
  if (x > 1000) throw std::out_of_range("x");
  return x;
}

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
int bounded_value(const Reading& r) {
  PORK_DEPENDS_RESULT(r.value);
  return bounded(r.value);
}

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
int shifted(const Reading& r) {
  PORK_DEPENDS_RESULT(r.value, r.offset);
  const int v = bounded_value(r);
  return v + r.offset;
}

// rules: STN-83
// expect: stone: assuming throws std::out_of_range
void check_limit(const Reading& r) {
  if (r.limit > 5) throw std::out_of_range("limit");
}

// rules: BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on r.limit, which PORK_DEPENDS does not allow
// expect-violation
int offset_after_the_check(const Reading& r) {
  PORK_DEPENDS_RESULT(r.offset);
  check_limit(r);
  return r.offset;
}

// rules: BRZ-2
// expect: bronze: assuming throws std::out_of_range
int offset_and_limit(const Reading& r) {
  PORK_DEPENDS_RESULT(r.offset, r.limit);
  check_limit(r);
  return r.offset;
}
