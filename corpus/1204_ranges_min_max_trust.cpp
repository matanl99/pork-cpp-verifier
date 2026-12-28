// std-trust: builtin
#include <algorithm>
#include <utility>
#include <vector>

// STN-23, STN-77: [alg.min.max], [alg.lex.comparison]. std::minmax and the
// std::ranges forms of min, max, clamp and lexicographical_compare are in
// the built-in std trust, as std::min, std::max, std::clamp and
// std::lexicographical_compare are. A result reference borrows the
// arguments (the loan model), and a comparison must be a strict weak
// ordering (STN-177).

// rules: STN-23
// expect: stone: assuming
bool minmax_of_list() {
  const auto r = std::minmax({3, 1, 3, 1});
  return r.first == 1 && r.second == 3;
}

// rules: STN-23
// expect: stone: assuming
int ranges_min_max_clamp(int x) {
  const int a = 1;
  const int b = 2;
  return std::ranges::min(a, b) + std::ranges::max(a, b) + std::ranges::clamp(x, 1, 3);
}

// rules: STN-23
// expect: stone: assuming
int ranges_max_of_range() {
  std::vector<int> c{3, 1, 4};
  return std::ranges::max(c);
}

// rules: STN-77
// expect: stone: assuming
bool ranges_lexicographical_compare_forms() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  return std::ranges::lexicographical_compare(c, d) &&
         std::ranges::lexicographical_compare(c.begin(), c.end(), d.begin(), d.end());
}

// rules: STN-62
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int clamp_of_temporary() {
  const int& r = std::ranges::clamp(5, 1, 3);
  return r;
}

// rules: STN-62
// expect: not-stone: loans: changes 'a' while 'r' borrows 'a[*]'
int max_kept_across_clear() {
  std::vector<int> a{1};
  std::vector<int> b{2};
  const auto& r = std::ranges::max(a, b);
  a.clear();
  return r[0];
}

// rules: STN-177
// expect: not-stone: calls std::ranges::min with the comparator a lambda (a <= b), which is not a strict weak ordering
int min_with_non_strict_order() {
  return std::ranges::min(1, 2, [](int a, int b) { return a <= b; });
}

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::ranges::lexicographical_compare' is 'c[*]' to 'd[*]'
bool lexicographical_compare_mixed_range() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  return std::ranges::lexicographical_compare(c.begin(), d.end(), d.begin(), c.end());
}
