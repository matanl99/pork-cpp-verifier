// std-trust: builtin
#include <ctime>

// rules: STN-14
// expect: stone
int midnight() {
  const std::tm stamp{};
  return stamp.tm_hour;
}

// rules: STN-14
// expect: stone
int minutes(int n) {
  // expect-warning: the initialisation of 'stamp' has no effect
  std::tm stamp{};
  stamp.tm_min = n;
  return stamp.tm_min;
}

// rules: STN-14
// expect: stone
int calendar() {
  // expect-warning: the initialisation of 'stamp' has no effect
  std::tm stamp = {};
  stamp.tm_sec = 2;
  stamp.tm_mday = 5;
  stamp.tm_mon = 6;
  stamp.tm_year = 100;
  stamp.tm_wday = 3;
  stamp.tm_yday = 15;
  stamp.tm_isdst = -1;
  return stamp.tm_sec + stamp.tm_mday + stamp.tm_mon + stamp.tm_year +
         stamp.tm_wday + stamp.tm_yday + stamp.tm_isdst;
}

// rules: STN-14
// expect: not-stone
int uninitialised() {
  std::tm stamp;
  return stamp.tm_year;
}

// rules: STN-14
// expect: not-stone
int copy_stamp() {
  std::tm stamp{};
  auto other = stamp;
  return other.tm_min;
}

// rules: STN-14
// expect: not-stone
const char* zone() {
  std::tm stamp{};
  return stamp.tm_zone;
}

// rules: STN-14
// expect: not-stone
int install_zone() {
  std::tm stamp{};
  stamp.tm_zone = "X";
  return stamp.tm_sec;
}

// rules: STN-14
// expect: not-stone
int alias() {
  std::tm stamp{};
  auto& hour = stamp.tm_hour;
  hour = 5;
  return stamp.tm_hour;
}

// rules: STN-14
// expect: not-stone
int* escape() {
  std::tm stamp{};
  int* result = &stamp.tm_mday;
  return result;
}

// rules: STN-14
// expect: not-stone
std::time_t convert() {
  std::tm stamp{};
  return std::mktime(&stamp);
}

// The second library call may overwrite the first result.
// rules: STN-14
// expect: not-stone
int shared(std::time_t time) {
  auto* local = std::localtime(&time);
  auto* utc = std::gmtime(&time);
  return local && utc ? local->tm_hour : 0;
}

namespace other {
struct tm { int tm_hour; int (*hook)(); };
}

// rules: STN-14
// expect: not-stone
int lookalike() {
  other::tm stamp{};
  return stamp.tm_hour;
}
