// std-trust: builtin
#include <algorithm>
#include <array>
#include <vector>

// STN-77: std::equal reads its two ranges and gives a bool ([alg.equal]);
// like std::mismatch it writes nothing, so two of its ranges may lie in one
// object with non-const iterators. std::swap_ranges writes both and stays
// rejected for that; a predicate that may write is rejected on its own.

// rules: STN-77
// expect: stone: assuming
bool halves_equal() {
  std::array<int, 4> a{1, 2, 1, 2};
  return std::equal(a.begin(), a.begin() + 2, a.begin() + 2);
}

// rules: STN-77
// expect: stone: assuming
bool halves_equal_two_ranges(std::vector<int>& v) {
  if (v.size() < 4) return false;
  return std::equal(v.begin(), v.begin() + 2, v.begin() + 2, v.end());
}

// rules: STN-77
// expect: stone: assuming
bool ranges_equal_itself(std::vector<int>& v) { return std::ranges::equal(v, v); }

// rules: STN-77
// expect: stone: assuming
bool halves_equal_by_predicate(std::vector<int>& v) {
  if (v.size() < 4) return false;
  return std::equal(v.begin(), v.begin() + 2, v.begin() + 2, [](int x, int y) { return x == y; });
}

// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::swap_ranges' may point into the same object
void swap_overlapping(std::vector<int>& v) {
  if (v.size() < 4) return;
  std::swap_ranges(v.begin(), v.begin() + 2, v.begin() + 1);
}

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::equal' is 'w[*]' to 'v[*]', which are not known to be the same object
bool mixed_second_range(std::vector<int>& v, std::vector<int>& w) {
  return std::equal(v.begin(), v.end(), w.begin(), v.end());
}
