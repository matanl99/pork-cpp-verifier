// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <ranges>
#include <vector>

// STN-74, STN-123: the difference of two iterators (`r - c.begin()`, an
// integer) reads them as a comparison does: inside an assert c.begin() only
// reads c, and a const iterator may be subtracted. Both must still point
// into the same object (the loan model, STN-62).

// rules: STN-21
// expect: stone
bool is_even(const int& x) { return x % 2 == 0; }

// rules: STN-74
// expect: stone: assuming
bool partition_point_at_two() {
  std::vector<int> c{3, 2, 1, 4};
  auto r = std::partition(c.begin(), c.end(), is_even);
  assert(r - c.begin() == 2);
  assert(c.end() - r == 2);
  return true;
}

// rules: STN-74
// expect: stone: assuming
bool partition_point_in_range() {
  std::vector<int> c{3, 2, 1, 4};
  auto r = std::partition(c.begin(), c.end(), is_even);
  assert(r <= c.end());
  return true;
}

// rules: STN-123
// expect: stone: assuming
long index_of_const_position() {
  std::vector<int> c{3, 2, 1, 4};
  const auto r = std::find(c.begin(), c.end(), 2);
  return r - c.begin();
}

// rules: STN-123
// expect: stone: assuming
long index_of_const_ranges_position() {
  std::vector<int> c{3, 2, 1, 4};
  const auto r = std::ranges::find(c, 2);
  return r - c.begin();
}

// An iterator from a const one still gives no write access.
// rules: STN-123
// expect: not-stone: writable access through a view read from a const object
int write_before_const_position() {
  std::vector<int> c{3, 2, 1, 4};
  const auto r = std::find(c.begin(), c.end(), 2);
  auto q = r - 1;
  *q = 5;
  return c[0];
}

// rules: STN-62
// expect: not-stone: loans: subtracts 'd[*]' from 'c[*]', which are not known to be the same object
bool difference_across_vectors() {
  std::vector<int> c{3, 2};
  std::vector<int> d{1};
  auto r = std::find(c.begin(), c.end(), 2);
  assert(r - d.begin() == 1);
  return true;
}

// rules: STN-62
// expect: not-stone: loans: compares 'c[*]' with 'd[*]', which are not known to be the same object
bool ordering_across_vectors() {
  std::vector<int> c{3, 2};
  std::vector<int> d{1};
  assert(c.begin() <= d.end());
  return true;
}
