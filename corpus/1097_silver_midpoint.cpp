// pork-args: --silver
// std-trust: builtin
//
// SLV-21: std::midpoint of two integers has a contract in contracts/std.c:
// half the sum, rounded towards the first argument, with no precondition
// and no overflow. A function that averages with it is Silver where
// (a + b) / 2 overflows. The floating-point overload has no contract.

#include <climits>
#include <cstdint>
#include <numeric>

#include "pork/annotations.hpp"

// rules: SLV-21
// expect: silver: assuming std::midpoint
int average(int a, int b) { return std::midpoint(a, b); }

// rules: SLV-5
// expect: stone: not silver (error): arithmetic overflow on signed +
int average_by_hand(int a, int b) { return (a + b) / 2; }

// rules: SLV-21
// The result lies between the two, rounded towards the first.
// expect: silver: assuming std::midpoint
long long between(long long a, long long b) {
  PORK_POST(long long m, a <= b ? (a <= m && m <= b) : (b <= m && m <= a));
  return std::midpoint(a, b);
}

// rules: SLV-21
// expect: silver: assuming std::midpoint
int up(int a) {
  PORK_PRE(a < INT_MAX);
  PORK_POST(int m, m == a + 1);
  return std::midpoint(a + 1, a);
}

// rules: SLV-21
// expect: silver: assuming std::midpoint
int down(int a) {
  PORK_PRE(a < INT_MAX);
  PORK_POST(int m, m == a);
  return std::midpoint(a, a + 1);
}

// rules: SLV-21
// The extremes: no overflow, and the exact value.
// expect: silver: assuming std::midpoint
bool extremes() {
  PORK_POST(bool r, r);
  unsigned long long top = std::midpoint(0ull, ULLONG_MAX);
  int low = std::midpoint(INT_MIN, INT_MAX);
  short tiny = std::midpoint(static_cast<short>(SHRT_MIN), static_cast<short>(SHRT_MAX));
  return top == ULLONG_MAX / 2 && low == -1 && tiny == -1;
}

// rules: SLV-21
// A wrong claim about the rounding is found.
// expect: stone: not silver (error): postcondition
int towards_b(int a, int b) {
  PORK_PRE(a == 1 && b == 2);
  PORK_POST(int m, m == 2);
  return std::midpoint(a, b);
}

// rules: SLV-21
// expect: stone: not silver (not supported): no contract for 'std::midpoint'
double of_doubles(double a, double b) { return std::midpoint(a, b); }
