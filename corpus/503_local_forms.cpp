// local language forms. A const local std::initializer_list from a
// braced list keeps its array (STN-71); a local class with member functions
// is an ordinary class (STN-14); `const auto& [a, b]` over a range of pairs,
// tuples or aggregates borrows the element (STN-97).
// std-trust: builtin
#include <algorithm>
#include <array>
#include <initializer_list>
#include <tuple>
#include <utility>
#include <vector>

// rules: STN-71
// expect: stone: assuming std::initializer_list
int weekly_total() {
  const auto days = {3, 0, 5, 2};
  int total = 0;
  for (int d : days) total += d;
  return total;
}

// rules: STN-71
// expect: stone: assuming std::find, std::initializer_list
bool is_vowel(char c) {
  const auto vowels = {'a', 'e', 'i', 'o', 'u'};
  return std::find(vowels.begin(), vowels.end(), c) != vowels.end();
}

// rules: STN-71
// expect: not-stone: which 'gaps' keeps alive only until it goes out of scope
int first_gap(int extra) {
  const int* seen = nullptr;
  {
    const auto gaps = {4, extra};
    seen = gaps.begin();
  }
  return seen != nullptr ? *seen : 0;
}

// rules: STN-71
// expect: not-stone: (std::initializer_list is only allowed as a parameter), or as a const local
int reassigned(int extra) {
  auto steps = {1, 2};
  steps = {extra};
  return static_cast<int>(steps.size());
}

// rules: STN-14
// expect: stone
int running_max(int count) {
  struct Peak {
    int best = 0;
    // rules: STN-14
    // expect: stone
    void offer(int v) {
      if (v > best) best = v;
    }
  };
  Peak peak;
  for (int i = 0; i < count % 50; ++i) peak.offer((i * 7) % 11);
  return peak.best;
}

// rules: STN-14
// expect: not-stone: calls non-stone
int ticket() {
  struct Dispenser {
    // rules: STN-14
    // expect: not-stone: has static storage
    static int take() {
      static int issued = 0;
      return ++issued;
    }
  };
  return Dispenser::take();
}

struct Leg {
  int from;
  int to;
};

// rules: STN-97
// expect: stone: assuming std::get
int span_sum(const std::vector<std::pair<int, int>>& ranges) {
  int total = 0;
  for (const auto& [lo, hi] : ranges) total += hi - lo;
  return total;
}

// rules: STN-97
// expect: stone: assuming
int route_length(const std::vector<Leg>& legs) {
  int total = 0;
  for (const auto& [from, to] : legs) total += to > from ? to - from : from - to;
  return total;
}

// rules: STN-97
// expect: stone: assuming std::get
int weighted() {
  const std::array<std::tuple<int, int>, 2> rows{{{2, 3}, {4, 5}}};
  int total = 0;
  for (const auto& [w, v] : rows) total += w * v;
  return total;
}

// rules: STN-97
// expect: not-stone: range-for structured bindings require const auto&
int clear_starts(std::vector<std::pair<int, int>>& ranges) {
  int total = 0;
  for (auto& [lo, hi] : ranges) {
    lo = 0;
    total += hi;
  }
  return total;
}

// rules: STN-97
// expect: not-stone: changes 'ranges' while '[lo, hi]' borrows
int grow_while_reading(std::vector<std::pair<int, int>>& ranges) {
  int total = 0;
  for (const auto& [lo, hi] : ranges) {
    ranges.push_back({hi, lo});
    total += lo;
  }
  return total;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"weekly_total", [] { return weekly_total() == 10 ? 0 : 1; }},
               {"is_vowel", [] { return is_vowel('e') && !is_vowel('x') ? 0 : 1; }},
               {"running_max", [] { return running_max(12) == 10 ? 0 : 1; }},
               {"span_sum", [] { return span_sum({{1, 4}, {2, 3}}) == 4 ? 0 : 1; }},
               {"route_length", [] { return route_length({{1, 5}, {5, 2}}) == 7 ? 0 : 1; }},
               {"weighted", [] { return weighted() == 26 ? 0 : 1; }})
#endif
