// std-trust: builtin
//
// STN-4, STN-62: std::transform_inclusive_scan and
// std::transform_exclusive_scan are trusted, with the roles of
// std::inclusive_scan ([transform.inclusive.scan], [transform.exclusive.scan]:
// the output may be the input's first position, no other position in it), and
// std::ranges::iota is trusted as std::iota ([numeric.iota]).

#include <functional>
#include <numeric>
#include <vector>

// rules: STN-4
// expect: stone
int twice(int x) { return 2 * x; }

// rules: STN-4, STN-62
// expect: stone: std::transform_inclusive_scan
bool scan_to_other() {
  std::vector<int> c{1, 4, 9, 16};
  std::vector<int> o(4);
  auto r = std::transform_inclusive_scan(c.begin(), c.end(), o.begin(), std::plus<>{}, twice);
  return r == o.end();
}

// The output may be the first position of the input.
// rules: STN-4, STN-62
// expect: stone: std::transform_exclusive_scan
bool scan_in_place() {
  std::vector<int> c{1, 4, 9, 16};
  auto r = std::transform_exclusive_scan(c.begin(), c.end(), c.begin(), 0, std::plus<>{}, twice);
  return r == c.end();
}

// Any other position in the input is refused.
// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::transform_inclusive_scan' may point into the same object
bool scan_shifted() {
  std::vector<int> c{1, 4, 9, 16, 0};
  auto r = std::transform_inclusive_scan(c.begin(), c.end() - 1, c.begin() + 1, std::plus<>{}, twice);
  return r == c.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::iota
bool iota_whole() {
  std::vector<int> c(4);
  auto r = std::ranges::iota(c, 3);
  return r.value == 7 && r.out == c.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::iota
bool iota_iterators() {
  std::vector<int> c(4);
  auto r = std::ranges::iota(c.begin(), c.end(), 3);
  return r.out == c.end();
}

// The result's position borrows c.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]' and is used later
bool iota_then_grow() {
  std::vector<int> c(4);
  auto r = std::ranges::iota(c, 3);
  c.push_back(1);
  return *r.out == 1;
}
