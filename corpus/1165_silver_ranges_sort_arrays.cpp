// pork-args: --silver
// std-trust: builtin
//
// SLV-131, SLV-167: std::ranges::sort(a) over all of a std::array<T, N> or
// a C array T[N] is std::sort over its two ends, also with
// std::ranges::less or std::ranges::greater as the comparator. Each case
// relies on the order the model gives: a division by zero is found when
// the order is wrong, and not otherwise.
#include <algorithm>
#include <array>
#include <functional>
#include <cmath>

// rules: SLV-131
// expect: silver: assuming std::array::operator[], std::ranges::sort, type std::array
int array_ascending(std::array<int, 4> a) {
  std::ranges::sort(a);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= a[1] && a[1] <= a[2] && a[2] <= a[3] ? 1 : 0);
}

// rules: SLV-131
// expect: stone: not silver (error): division by zero
int array_ascending_bad(std::array<int, 3> a) {
  std::ranges::sort(a);
  return 10 / (a[0] >= a[2] ? 1 : 0);
}

// rules: SLV-131
// expect: silver: assuming std::ranges::sort
int c_array_ascending(int x, int y, int z) {
  int a[3] = {x, y, z};
  std::ranges::sort(a);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0] <= a[1] && a[1] <= a[2] ? 1 : 0);
}

// rules: SLV-131
// expect: stone: not silver (error): division by zero
int c_array_strict_bad(int x, int y) {
  int a[2] = {x, y};
  std::ranges::sort(a);
  return 10 / (a[0] < a[1] ? 1 : 0);
}

// rules: SLV-131, SLV-167
// expect: silver: assuming std::array::operator[], std::ranges::sort, type std::array
int array_greater(std::array<int, 3> a) {
  std::ranges::sort(a, std::ranges::greater{});
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (a[0] >= a[1] && a[1] >= a[2] ? 1 : 0);
}

// rules: SLV-131, SLV-167
// expect: stone: not silver (error): division by zero
int array_greater_bad(std::array<int, 3> a) {
  std::ranges::sort(a, std::ranges::greater{});
  return 10 / (a[0] <= a[2] ? 1 : 0);
}

// rules: SLV-131, SLV-167
// expect: silver: assuming std::ranges::sort
int c_array_less(int x, int y) {
  int a[2] = {x, y};
  std::ranges::sort(a, std::ranges::less{});
  return 10 / (a[0] <= a[1] ? 1 : 0);
}

// A value that may be NaN, unlike a parameter's.
[[clang::annotate("pork::trusted")]] double read_sensor();

// A NaN breaks the strict weak ordering, as for std::sort.
// rules: SLV-131, SLV-167
// expect: stone: not silver (error): precondition of 'std::ranges::sort': operator< is a strict weak ordering (no NaN)
int array_nan() {
  double d = read_sensor();
  if (!std::isnan(d)) return 0;
  std::array<double, 2> a{d, 1.0};
  std::ranges::sort(a);
  return 1;
}
