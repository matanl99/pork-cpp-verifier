// std-trust: builtin
//
// STN-4, STN-62: the std::ranges folds ([alg.fold]) are trusted: fold_left,
// fold_left_first, fold_right, fold_right_last, fold_left_with_iter and
// fold_left_first_with_iter, over a range or over first and last. first and
// last are an interval in one object. f is called with the element's
// reference, so it may change the elements; the in member of a _with_iter
// result is a position in the range.

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_left
int sum_whole() {
  std::vector<int> c{1, 2, 3};
  return std::ranges::fold_left(c, 0, std::plus<>{});
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_left
int sum_iterators() {
  std::vector<int> c{1, 2, 3};
  return std::ranges::fold_left(c.begin(), c.end(), 0, [](int a, int b) { return a + b; });
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_right
int from_the_right() {
  std::vector<int> c{1, 2, 3};
  return std::ranges::fold_right(c, 0, std::minus<>{});
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_left_first
int first_or_zero() {
  std::vector<int> c{1, 2, 3};
  auto r = std::ranges::fold_left_first(c, std::plus<>{});
  return r.value_or(0);
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_right_last
int last_or_zero() {
  std::vector<int> c{1, 2, 3};
  auto r = std::ranges::fold_right_last(c, std::plus<>{});
  return r.value_or(0);
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_left_with_iter
bool with_iter_whole() {
  std::vector<int> c{1, 2, 3};
  auto r = std::ranges::fold_left_with_iter(c, 0, std::plus<>{});
  return r.in == c.end() && r.value == 6;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_left_first_with_iter
bool first_with_iter_iterators() {
  std::vector<int> c{1, 2, 3};
  auto r = std::ranges::fold_left_first_with_iter(c.begin(), c.end(), std::plus<>{});
  return r.in == c.end() && r.value.has_value();
}

// f may change the elements through the reference it is given.
// rules: STN-4, STN-62
// expect: stone: std::ranges::fold_left
int clears_while_folding() {
  std::vector<int> c{1, 2, 3};
  return std::ranges::fold_left(c, 0, [](int a, int& b) {
    int t = b;
    b = 0;
    return a + t;
  });
}

// The in member borrows c.
// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]' and is used later
bool with_iter_then_grow() {
  std::vector<int> c{1, 2, 3};
  auto r = std::ranges::fold_left_with_iter(c, 0, std::plus<>{});
  c.push_back(4);
  return r.in == c.end();
}

// first and last shall be in one object.
// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::ranges::fold_right' is 'c[*]' to 'd[*]'
int two_objects() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{4};
  return std::ranges::fold_right(c.begin(), d.end(), 0, std::plus<>{});
}

// f shall not change the vector it folds over through a capture.
// rules: STN-62
// expect: not-stone: lambda argument writes 'c', captured by reference
int grows_while_folding() {
  std::vector<int> c{1, 2, 3};
  return std::ranges::fold_left(c, 0, [&c](int a, int b) {
    c.push_back(b);
    return a;
  });
}
