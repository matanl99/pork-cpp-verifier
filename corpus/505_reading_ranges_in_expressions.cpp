// STN-21: accumulate, reduce, inner_product and ranges::distance
// read their ranges, so begin()/end() handed to them are reads also inside
// a larger expression or an output statement. A lambda that writes the
// elements makes the call writing again (STN-156).
// std-trust: builtin
#include <algorithm>
#include <iostream>
#include <iterator>
#include <numeric>
#include <ranges>
#include <vector>

// rules: STN-21
// expect: stone: assuming std::accumulate
int total_plus_bonus(std::vector<int>& scores) { return std::accumulate(scores.begin(), scores.end(), 0) + 5; }

// rules: STN-21
// expect: stone: assuming std::inner_product
long weighted_score(std::vector<long>& weights, std::vector<long>& marks) {
  if (weights.size() != marks.size()) return 0;
  return std::inner_product(weights.begin(), weights.end(), marks.begin(), 0L) * 2;
}

// rules: STN-21
// expect: stone: assuming output std::cout, std::accumulate
void report_total(std::vector<int>& scores) {
  std::cout << "total " << std::accumulate(scores.begin(), scores.end(), 0) << '\n';
}

// rules: STN-21
// expect: stone: assuming std::ranges::begin, std::ranges::distance, std::ranges::end
int length_plus_header(std::vector<int>& rows) {
  return static_cast<int>(std::ranges::distance(std::ranges::begin(rows), std::ranges::end(rows))) + 1;
}

// iota writes through the iterators: still a side effect inside the expression.
// rules: STN-21
// expect: not-stone: side effect inside expression
int numbered(std::vector<int>& slots) { return (std::iota(slots.begin(), slots.end(), 1), 0) + 1; }

// A lambda taking the element by reference may write it: the count is a
// write of the vector, next to a read of it.
// rules: STN-21, STN-156, STN-189
// expect: not-stone: which may change the elements it is given (STN-189
long reset_and_count(std::vector<int>& flags) {
  if (flags.empty()) return 0;
  return std::count_if(flags.begin(), flags.end(), [](int& f) { f = 0; return true; }) + flags[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"total_plus_bonus", [] { std::vector<int> s{1, 2}; return total_plus_bonus(s) == 8 ? 0 : 1; }},
               {"weighted_score", [] { std::vector<long> w{1, 2}, m{3, 4}; return weighted_score(w, m) == 22 ? 0 : 1; }},
               {"report_total", [] { std::vector<int> s{4}; report_total(s); return 0; }},
               {"length_plus_header", [] { std::vector<int> r{1, 2, 3}; return length_plus_header(r) == 4 ? 0 : 1; }})
#endif
