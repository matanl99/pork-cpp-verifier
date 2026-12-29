// std-trust: builtin
#include <ctime>
#include <pork/annotations.hpp>

// rules: BRZ-2, BRZ-7, STN-14
// expect: bronze
int minutes(int n) {
  PORK_DEPENDS_RESULT(n);
  std::tm stamp{};
  stamp.tm_min = n;
  return stamp.tm_min;
}

// rules: BRZ-2, BRZ-7
// expect: bronze
int split(int hours, int minutes, int& out) {
  PORK_DEPENDS_RESULT(hours);
  PORK_DEPENDS(out, minutes);
  std::tm a = {};
  std::tm b{};
  a.tm_hour = hours;
  b.tm_min = minutes;
  out = b.tm_min;
  return a.tm_hour;
}

// rules: BRZ-7
// expect: stone: not bronze: the result depends on n
// expect-violation
int omitted(int n) {
  PORK_DEPENDS_RESULT();
  std::tm stamp{};
  stamp.tm_mday = n;
  return stamp.tm_mday;
}

// Individual stores are still checked.
// rules: BRZ-7
// expect: stone: not bronze: the assignment to 'stamp.tm_min'
// expect-violation
int overwritten(int n) {
  PORK_DEPENDS_RESULT();
  std::tm stamp{};
  // expect-warning: the assignment to 'stamp.tm_min' has no effect
  stamp.tm_min = n;
  stamp.tm_min = 5;
  return stamp.tm_min;
}

// rules: BRZ-7
// expect: stone
int unused(int n) {
  // expect-warning: the initialisation of 'stamp' has no effect
  std::tm stamp{};
  return n;
}

// rules: BRZ-7
// expect: stone: not bronze: the initialisation of 'value'
// expect-violation
int ordinary(int n) {
  PORK_DEPENDS_RESULT(n);
  // expect-warning: the initialisation of 'value' has no effect
  int value{};
  value = n;
  return value;
}
