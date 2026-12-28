// std-trust: builtin
// STN-177: lower_bound and upper_bound ask only a partitioned range
// ([alg.binary.search]): a non-strict comparator is accepted there. The
// other binary searches keep refusing it, naming their clause.
#include <algorithm>
#include <functional>
#include <vector>

// rules: STN-177
// expect: stone: assuming
long first_above(const std::vector<int>& c) {
  auto it = std::lower_bound(c.begin(), c.end(), 2, [](const auto& x, const auto& y) { return x <= y; });
  return it - c.begin();
}

// rules: STN-177
// expect: stone: assuming
long upper_by_less_equal(const std::vector<int>& c) {
  auto it = std::upper_bound(c.begin(), c.end(), 2, std::less_equal<>{});
  return it - c.begin();
}

// rules: STN-177
// expect: not-stone: calls std::binary_search with the comparator a lambda (a <= b), for which comp(a, b) does not rule out comp(b, a) (STN-177, [alg.binary.search])
bool found_by_less_equal(const std::vector<int>& c) {
  return std::binary_search(c.begin(), c.end(), 2, [](int x, int y) { return x <= y; });
}

// rules: STN-177
// expect: not-stone: calls std::equal_range with the comparator std::less_equal<void>, for which comp(a, b) does not rule out comp(b, a) (STN-177, [alg.binary.search])
long run_by_less_equal(const std::vector<int>& c) {
  auto r = std::equal_range(c.begin(), c.end(), 2, std::less_equal<>{});
  return r.second - r.first;
}

// rules: STN-177
// expect: not-stone: calls std::ranges::lower_bound with the comparator a lambda (a <= b), which is not a strict weak ordering (STN-177, [alg.binary.search], indirect_strict_weak_order)
long ranges_first_above(const std::vector<int>& c) {
  auto it = std::ranges::lower_bound(c, 2, [](int x, int y) { return x <= y; });
  return it - c.begin();
}

// rules: STN-177
// expect: not-stone: calls std::sort with the comparator a lambda (a <= b), which is not a strict weak ordering (STN-177, [alg.sorting])
void sorted_by_less_equal(std::vector<int>& c) {
  std::sort(c.begin(), c.end(), [](int x, int y) { return x <= y; });
}
