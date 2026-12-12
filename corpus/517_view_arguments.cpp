// STN-35: a view built as an argument of a std call whose result is
// an integer or a bool is a temporary that lives for the call, as a view in
// the range of a range-for, and is checked as there. The call's other
// code-running arguments only read what the view gives them.
// std-trust: builtin
#include <algorithm>
#include <ranges>
#include <vector>

// rules: STN-35
// expect: stone
static bool is_even(int score) { return score % 2 == 0; }

// rules: STN-35
// expect: stone: assuming std::ranges::distance
long even_scores(const std::vector<int>& scores) {
  return std::ranges::distance(scores | std::views::filter(is_even));
}

// rules: STN-35
// expect: stone: assuming std::ranges::count_if
long even_in_top(std::vector<int>& scores) {
  return std::ranges::count_if(scores | std::views::take(3), is_even) + scores.size();
}

// rules: STN-35
// expect: stone: assuming std::ranges::any_of
bool any_doubled_over(const std::vector<int>& scores, int limit) {
  return std::ranges::any_of(scores | std::views::transform([](int s) { return s * 2; }),
                             [limit](int s) { return s > limit; });
}

// rules: STN-35
// expect: stone: assuming precondition views::iota(a, b) with a <= b
long steps(int from, int to) { return std::ranges::distance(std::views::iota(from, to)); }

// rules: STN-35
// expect: not-stone: a view argument against views::iota(a, b) with a <= b
long backwards() { return std::ranges::distance(std::views::iota(5, 1)); }

// rules: STN-35
// expect: not-stone: writes through a filter_view
long bump_even(std::vector<int>& scores) {
  return std::ranges::count_if(scores | std::views::filter(is_even), [](int& s) {
    ++s;
    return true;
  });
}

// rules: STN-35
// expect: not-stone: lambda of a view writes 'scores', captured by reference
long grow_while_counting(std::vector<int>& scores) {
  return std::ranges::distance(scores | std::views::filter([&](int s) {
                                 scores.push_back(s);
                                 return true;
                               }));
}

// The result is an iterator, not a number: the view is not accepted here.
// rules: STN-35
// expect: not-stone: expression of type
bool has_even_two(const std::vector<int>& scores) {
  auto evens = std::ranges::find(scores | std::views::filter(is_even), 2);
  return !std::same_as<decltype(evens), std::ranges::dangling>;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"even_scores", [] { return even_scores({1, 2, 4, 5}) == 2 ? 0 : 1; }},
               {"even_in_top", [] {
                  std::vector<int> s{2, 3, 4, 6};
                  return even_in_top(s) == 6 ? 0 : 1;
                }},
               {"any_doubled_over", [] { return any_doubled_over({1, 5}, 9) && !any_doubled_over({1}, 9) ? 0 : 1; }},
               {"steps", [] { return steps(2, 7) == 5 ? 0 : 1; }},
               {"steps#reversed", [] { return steps(7, 2) >= 0 ? 0 : 1; }},
               {"bump_even", [] {
                  std::vector<int> s{2, 4};
                  return bump_even(s) >= 0 ? 0 : 1;
                }})
#endif
