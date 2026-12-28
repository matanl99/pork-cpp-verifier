// std-trust: builtin
//
// STN-4, STN-62: std::merge and std::ranges::merge are trusted, and std::merge
// and the std::ranges::merge iterator form have roles ([alg.merge]). The two inputs are intervals, each in one object, and may be
// the same; the output shall not overlap either. std::merge's result is a
// position in the output.

#include <algorithm>
#include <functional>
#include <iterator>
#include <vector>

// rules: STN-4, STN-62
// expect: stone: std::merge
bool merge_two() {
  std::vector<int> a{1, 2, 2};
  std::vector<int> b{2, 3};
  std::vector<int> o(5);
  auto r = std::merge(a.begin(), a.end(), b.begin(), b.end(), o.begin());
  return r == o.end();
}

// Both inputs may be the same range.
// rules: STN-4, STN-62
// expect: stone: std::merge
bool merge_with_itself() {
  std::vector<int> a{1, 2, 2};
  std::vector<int> o(6);
  auto r = std::merge(a.begin(), a.end(), a.begin(), a.end(), o.begin(), std::less<>{});
  return r == o.end();
}

// rules: STN-4, STN-62
// expect: stone: std::back_inserter
bool merge_appends() {
  std::vector<int> a{3, 2};
  std::vector<int> b{4, 1};
  std::vector<int> o;
  std::merge(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(o), std::greater<>{});
  return o.size() == 4;
}

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 5 of 'std::merge' may point into the same object ('a[*]')
bool merge_into_an_input() {
  std::vector<int> a{1, 2, 2, 0, 0};
  std::vector<int> b{2, 3};
  auto r = std::merge(a.begin(), a.begin() + 3, b.begin(), b.end(), a.begin());
  return r == a.end();
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::merge' is 'a[*]' to 'b[*]'
bool merge_mixed_range() {
  std::vector<int> a{1, 2};
  std::vector<int> b{3};
  std::vector<int> o(3);
  auto r = std::merge(a.begin(), b.end(), b.begin(), b.end(), o.begin());
  return r == o.end();
}

// The result borrows the output.
// rules: STN-62
// expect: not-stone: loans: changes 'o' while 'r' borrows 'o[*]' and is used later
bool merge_then_grow() {
  std::vector<int> a{1, 2};
  std::vector<int> b{3};
  std::vector<int> o(3);
  auto r = std::merge(a.begin(), a.end(), b.begin(), b.end(), o.begin());
  o.push_back(1);
  return r == o.end();
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::merge
int ranges_merge_iterators() {
  std::vector<int> a{1, 2, 2};
  std::vector<int> b{2, 3};
  std::vector<int> o(5);
  std::ranges::merge(a.begin(), a.end(), b.begin(), b.end(), o.begin());
  return o[4];
}

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 5 of 'std::ranges::merge' may point into the same object ('a[*]')
int ranges_merge_into_an_input() {
  std::vector<int> a{1, 2, 2, 0, 0};
  std::vector<int> b{2, 3};
  std::ranges::merge(a.begin(), a.begin() + 3, b.begin(), b.end(), a.begin() + 1);
  return a[4];
}
