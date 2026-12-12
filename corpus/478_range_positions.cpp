// STN-77, STN-87: range forms of the std::ranges algorithms.
// partial_sort, nth_element, rotate and inplace_merge take (r, middle), where
// middle is a position in r (positionIn); transform may write to
// ranges::begin(r), written as the same expression (beginOf). Results that
// bundle positions (minmax_element, mismatch) give their members' loans,
// remove's result is a position in the container, and for_each's result may
// be discarded. Other aliasing stays rejected.
// std-trust: builtin
#include <algorithm>
#include <vector>

// rules: STN-87
// expect: stone: assuming
void best_three(std::vector<int>& scores) {
  if (scores.size() >= 3) std::ranges::partial_sort(scores, scores.begin() + 3);
}

// rules: STN-87
// expect: stone: assuming
void shift_left_once(std::vector<int>& cells) {
  if (!cells.empty()) std::ranges::rotate(cells, cells.begin() + 1);
}

// rules: STN-87
// expect: stone: assuming
void median_first(std::vector<int>& xs) {
  if (!xs.empty()) std::ranges::nth_element(xs, xs.begin() + static_cast<long>(xs.size() / 2));
}

// rules: STN-87
// expect: stone: assuming
void tripled(std::vector<int>& xs) {
  std::ranges::transform(xs, xs.begin(), [](int x) { return x * 3; });
}

// rules: STN-87
// expect: stone: assuming
int spread(const std::vector<int>& xs) {
  if (xs.empty()) return 0;
  const auto bounds = std::minmax_element(xs.begin(), xs.end());
  return *bounds.second - *bounds.first;
}

// rules: STN-87
// expect: stone: assuming
bool same_prefix(const std::vector<int>& a, const std::vector<int>& b) {
  return std::ranges::mismatch(a, b).in1 == a.end();
}

// rules: STN-87
// expect: stone: assuming
long drop_zeros(std::vector<int>& xs) {
  const auto tail = std::ranges::remove(xs, 0);
  return static_cast<long>(tail.size());
}

// rules: STN-87
// expect: stone: assuming
void visit_all(std::vector<int>& xs) {
  std::ranges::for_each(xs, [](int& x) { x += 1; });
}

// Counter cases.

// Another position than begin as the output of transform.
// rules: STN-87
// expect: not-stone: may be the same object and one is changed
void shifted_transform(std::vector<int>& xs) {
  if (!xs.empty()) std::ranges::transform(xs, xs.begin() + 1, [](int x) { return x; });
}

// copy into its own range has no such role.
// rules: STN-87
// expect: not-stone: may be the same object and one is changed
void copy_into_self(std::vector<int>& xs) {
  if (!xs.empty()) std::ranges::copy(xs, xs.begin() + 1);
}

// remove's result points into the container: a later push_back ends it.
// rules: STN-62
// expect: not-stone: loans
long tail_after_growth(std::vector<int>& xs) {
  const auto tail = std::ranges::remove(xs, 0);
  xs.push_back(1);
  return static_cast<long>(tail.size());
}

// The members of minmax_element's pair point into the vector.
// rules: STN-62
// expect: not-stone: loans
int spread_after_clear(std::vector<int>& xs) {
  if (xs.empty()) return 0;
  const auto bounds = std::minmax_element(xs.begin(), xs.end());
  xs.clear();
  return *bounds.second - *bounds.first;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"best_three", [] {
                  std::vector<int> s{5, 1, 4, 2, 3};
                  best_three(s);
                  return s[0] == 1 && s[1] == 2 && s[2] == 3 ? 0 : 1;
                }},
               {"drop_zeros", [] {
                  std::vector<int> s{0, 1, 0, 2};
                  return drop_zeros(s) == 2 ? 0 : 1;
                }},
               {"spread", [] { return spread({4, 9, 1}) == 8 ? 0 : 1; }});
#endif
