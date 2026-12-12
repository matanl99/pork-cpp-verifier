// STN-35: a view built in the range of a range-for borrows its container as
// an iterator does. Lambdas and function names given to filter and
// transform are checked; the loop variable only reads. The preconditions
// of iota, take and drop are checked for constants and otherwise left to
// Silver as an assumption.
// std-trust: builtin
#include <ranges>
#include <vector>

// rules: STN-62
// expect: square: stone
static int square(int x) { return x * x; }
// rules: STN-62
// expect: positive: stone
static bool positive(int x) { return x > 0; }

// rules: STN-35
// expect: stone: assuming precondition views::iota(a, b) with a <= b
long triangle(int n) {
  long total = 0;
  for (const int k : std::views::iota(1, n + 1)) total += k;
  return total;
}

// rules: STN-35
// expect: stone: assuming
int positive_squares(const std::vector<int>& xs) {
  int total = 0;
  for (const int y : xs | std::views::filter(positive) | std::views::transform(square)) total += y;
  return total;
}

// rules: STN-35
// expect: stone: assuming
int last_two(const std::vector<int>& xs) {
  int total = 0;
  for (const int y : xs | std::views::reverse | std::views::take(2)) total += y;
  return total;
}

// rules: STN-35
// expect: stone: assuming precondition views::drop(n) with n >= 0
int below_limit_after(const std::vector<int>& xs, int skip, int limit) {
  int count = 0;
  for (const int y : xs | std::views::drop(skip) | std::views::filter([&limit](int z) { return z < limit; }))
    count += y > 0 ? 1 : 0;
  return count;
}

// rules: STN-35
// expect: bump_odd: not-stone: writes through a filter_view
int bump_odd(std::vector<int>& xs) {
  for (int& y : xs | std::views::filter([](int z) { return z % 2 != 0; })) y += 1;
  return 0;
}

// rules: STN-35
// expect: grow_while_viewing: not-stone: loans
int grow_while_viewing(std::vector<int>& xs) {
  for (const int y : xs | std::views::transform(square)) xs.push_back(y);
  return 0;
}

// rules: STN-35
// expect: counting_lambda: not-stone: lambda of a view writes 'calls'
int counting_lambda(const std::vector<int>& xs) {
  int calls = 0;
  for (const int y : xs | std::views::filter([&calls](int z) { calls += 1; return z > 0; })) calls += y;
  return calls;
}

// rules: STN-35
// expect: negative_take: not-stone: against views::take(n) with n >= 0
int negative_take(const std::vector<int>& xs) {
  int total = 0;
  for (const int y : xs | std::views::take(-2)) total += y;
  return total;
}

// rules: STN-35
// expect: endless: not-stone
int endless(int stop) {
  for (const int k : std::views::iota(0)) {
    if (k == stop) return k;
  }
  return -1;
}

// rules: STN-35
// expect: stored_view: not-stone
int stored_view(const std::vector<int>& xs) {
  auto view = xs | std::views::transform(square);
  int total = 0;
  for (const int y : view) total += y;
  return total;
}

// The view's iterators used by hand: begin() of iota(a, b) with a > b never
// reaches end() ([range.iota.view]), and no precondition is shown here.
// rules: STN-35
// expect: by_hand: not-stone: with no definition
int by_hand(int from, int to) {
  auto numbers = std::views::iota(from, to);
  const auto stop = numbers.end();
  int total = 0;
  for (auto at = numbers.begin(); at != stop; ++at) total += *at;
  return total;
}

// The same view functions in a range-for first do not cover the hand-made
// loop after it: each place is a call of its own.
// rules: STN-35
// expect: loop_then_by_hand: not-stone: with no definition
int loop_then_by_hand(int from, int to) {
  int total = 0;
  for (const int k : std::views::iota(0, 3)) total += k;
  auto numbers = std::views::iota(from, to);
  for (auto at = numbers.begin(); at != numbers.end(); ++at) total += *at;
  return total;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"triangle", [] { return triangle(4) == 10 && triangle(0) == 0 ? 0 : 1; }},
               {"triangle#2", [] { return triangle(-5) == 0 ? 0 : 1; }},
               {"positive_squares", [] { return positive_squares({-2, 3, 1}) == 10 ? 0 : 1; }},
               {"last_two", [] { return last_two({1, 2, 3}) == 5 && last_two({}) == 0 ? 0 : 1; }},
               {"below_limit_after", [] { return below_limit_after({5, 1, 2, 9}, 1, 3) == 2 ? 0 : 1; }},
               {"below_limit_after#2", [] { return below_limit_after({5, 1}, -1, 3) >= 0 ? 0 : 1; }},
               {"bump_odd", [] { std::vector<int> v{1, 2, 3}; return bump_odd(v); }},
               {"grow_while_viewing", [] { std::vector<int> v{1, 2}; return grow_while_viewing(v); }})
#endif
