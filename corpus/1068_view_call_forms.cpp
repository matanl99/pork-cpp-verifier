// STN-35, [range.adaptor.object]: an adaptor called with its range is the
// same view as the pipe: `views::reverse(r)` is `r | views::reverse`, and
// `views::take(r, n)` is `r | views::take(n)`. Both spellings get the same
// checks, over a built-in array as over a container.
// std-trust: builtin
#include <array>
#include <iterator>
#include <ranges>
#include <vector>

// rules: STN-62
// expect: positive: stone
static bool positive(int x) { return x > 0; }

// rules: STN-35
// expect: stone: assuming
int reversed_array(const int (&a)[4]) {
  int total = 0;
  for (const int x : std::views::reverse(a)) total += x;
  return total;
}
// rules: STN-35
// expect: stone: assuming
int reversed_std_array(const std::array<int, 4>& a) {
  int total = 0;
  for (const int x : std::views::reverse(a)) total += x;
  return total;
}
// rules: STN-35
// expect: stone: assuming
int first_two_reversed(const std::vector<int>& xs) {
  int total = 0;
  for (const int x : std::views::reverse(std::views::take(xs, 2))) total += x;
  return total;
}
// rules: STN-35
// expect: stone: assuming
int positives(const std::vector<int>& xs) {
  int total = 0;
  for (const int x : std::views::filter(xs, positive) | std::views::reverse) total += x;
  return total;
}
// rules: STN-35
// expect: stone: assuming precondition views::drop(n) with n >= 0
int after(const int (&a)[4], int n) {
  int total = 0;
  for (const int x : std::views::drop(a, n)) total += x;
  return total;
}
// rules: STN-35
// expect: stone: assuming std::ranges::distance
long count_positives(const std::vector<int>& xs) { return std::ranges::distance(std::views::filter(xs, positive)); }

// rules: STN-35
// expect: not-stone: range-for over a view against views::take(n) with n >= 0
int negative_take(const int (&a)[4]) {
  int total = 0;
  for (const int x : std::views::take(a, -1)) total += x;
  return total;
}
// rules: STN-35
// expect: not-stone: lambda captures
int writes_through(int (&a)[4]) {
  int total = 0;
  for (const int x : std::views::transform(a, [&](int v) { a[0] = v; return v; })) total += x;
  return total;
}
