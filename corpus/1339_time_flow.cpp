// pork-args: --no-warnings
// std-trust: builtin
#include <ctime>
#include <pork/annotations.hpp>

// rules: BRZ-2
// expect: bronze
int minutes(int n) {
  PORK_DEPENDS_RESULT(n);
  std::tm stamp{};
  stamp.tm_min = n;
  return stamp.tm_min | stamp.tm_hour;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on n
// expect-violation
int omitted(int n) {
  PORK_DEPENDS_RESULT();
  std::tm stamp{};
  stamp.tm_min = n;
  return stamp.tm_min;
}

// rules: BRZ-2
// expect: bronze
int separate(int h, int m, int& out) {
  PORK_DEPENDS(out, m);
  PORK_DEPENDS_RESULT(h);
  std::tm stamp = {};
  stamp.tm_min = m;
  stamp.tm_hour = h;
  out = stamp.tm_min;
  return stamp.tm_hour | stamp.tm_sec;
}

// rules: BRZ-2, BRZ-7
// expect: stone: not bronze: the assignment to 'stamp.tm_sec'
// expect-violation
int overwritten(int n) {
  PORK_DEPENDS_RESULT();
  std::tm stamp{};
  stamp.tm_sec = n;
  stamp.tm_sec = 0;
  return stamp.tm_sec | stamp.tm_min;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on take
// expect-violation
int conditional(int n, bool take) {
  PORK_DEPENDS_RESULT(n);
  std::tm stamp{};
  if (take) stamp.tm_mon = n;
  return stamp.tm_mon;
}

// rules: STN-14
// expect: not-stone
int escaped(int n) {
  std::tm stamp{};
  auto& hour = stamp.tm_hour;
  hour = n;
  return stamp.tm_hour;
}
