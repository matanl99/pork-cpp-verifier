// pork-args: --silver
// std-trust: builtin
//
// SLV-166, STN-35: a range-for over views::iota, filter or transform is a
// loop over the numbers or the container's elements.

#include <array>
#include <pork/annotations.hpp>
#include <ranges>

// rules: SLV-166
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-166
// expect: silver
int triple(int y) {
  PORK_PRE(y > -1000 && y < 1000);
  return y * 3;
}

// rules: SLV-166, STN-35
// expect: silver: assuming
int sum_below_ten() {
  int s = 0;
  for (int i : std::views::iota(0, 10)) s += i;
  return expect_value(s, 45);
}

// rules: SLV-166, STN-35
// expect: stone: not silver: precondition of 'std::views::iota': a <= b
int last_of(int a, int b) {
  int last = a;
  for (int i : std::views::iota(a, b)) last = i;
  return last;
}

// rules: SLV-166, STN-35
// expect: silver: assuming
int sum_positive() {
  const std::array<int, 5> a{4, -1, 2, -7, 1};
  int s = 0;
  for (int x : a | std::views::filter([](int y) { return y > 0; })) s += x;
  return expect_value(s, 7);
}

// rules: SLV-166, STN-35
// expect: stone: not silver: precondition of 'expect_value'
int sum_positive_wrong() {
  const std::array<int, 5> a{4, -1, 2, -7, 1};
  int s = 0;
  for (int x : a | std::views::filter([](int y) { return y > 0; })) s += x;
  return expect_value(s, 0);
}

// rules: SLV-166, STN-35
// expect: silver: assuming
int sum_tripled() {
  const std::array<int, 3> a{1, 2, 3};
  int s = 0;
  for (int x : a | std::views::transform(triple)) s += x;
  return expect_value(s, 18);
}

// A local lambda variable keeps the copy it took when it was made.
// rules: SLV-166, STN-35
// expect: silver: assuming
int count_at_least(int k) {
  PORK_PRE(k > 0 && k < 10);
  const std::array<int, 3> a{1, 2, 3};
  auto big = [k](int y) { return y >= k; };
  int n = 0;
  for (int x : a | std::views::filter(big)) n += x > 0 ? 1 : 0;
  return n;
}

// rules: SLV-166, STN-35
// expect: stone: not silver: cannot translate to C: lambda in a view that captures by copy
int count_inline(int k) {
  const std::array<int, 3> a{1, 2, 3};
  int n = 0;
  for (int x : a | std::views::filter([k](int y) { return y >= k; })) n += x > 0 ? 1 : 0;
  return n;
}
