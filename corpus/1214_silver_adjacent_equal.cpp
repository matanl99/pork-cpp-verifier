// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-213: std::adjacent_find and std::equal over vector iterators.
#include <algorithm>
#include <cassert>
#include <vector>

struct Tag {
  int id;
};

// rules: SLV-213
// expect: silver: assuming
bool first_repeat() {
  std::vector<int> c{1, 2, 2, 3, 3};
  auto it = std::adjacent_find(c.begin(), c.end());
  long d = it - c.begin();
  assert(d == 1);
  return true;
}

// rules: SLV-213
// expect: second_repeat: stone: not silver (error): assertion 'd == 3'
bool second_repeat() {
  std::vector<int> c{1, 2, 2, 3, 3};
  auto it = std::adjacent_find(c.begin(), c.end());
  long d = it - c.begin();
  assert(d == 3);
  return true;
}

// rules: SLV-213
// expect: silver: assuming
bool no_repeat_is_end() {
  std::vector<int> c{1, 2, 3};
  auto it = std::adjacent_find(c.begin(), c.end());
  assert(it == c.end());
  return true;
}

// rules: SLV-213
// expect: silver: assuming
bool first_descent() {
  std::vector<int> c{1, 2, 4, 3};
  auto it = std::adjacent_find(c.begin(), c.end(), [](int x, int y) { return x > y; });
  long d = it - c.begin();
  assert(d == 2);
  return true;
}

// rules: SLV-213
// expect: silver: assuming
bool repeated_tag() {
  std::vector<Tag> c{{1}, {2}, {2}};
  auto it = std::adjacent_find(c.begin(), c.end(), [](const Tag& x, const Tag& y) { return x.id == y.id; });
  long d = it - c.begin();
  assert(d == 1);
  return true;
}

// rules: SLV-213
// expect: silver: assuming
bool prefix_equal() {
  std::vector<int> a{1, 2, 3};
  std::vector<int> b{1, 2, 3, 4};
  bool three = std::equal(a.begin(), a.end(), b.begin());
  bool four = std::equal(a.begin(), a.end(), b.begin(), b.end());
  assert(three && !four);
  return three;
}

// The second range is shorter than the first.
// rules: SLV-213
// expect: short_second: stone: not silver (error): precondition of 'std::equal': [first2, first2 + (last1 - first1)) is a valid range
bool short_second() {
  std::vector<int> a{1, 2, 3};
  std::vector<int> b{1, 2};
  return std::equal(a.begin(), a.end(), b.begin());
}

// rules: SLV-213
// expect: silver: assuming
bool shifted_by_one() {
  std::vector<int> a{1, 2, 3};
  std::vector<long> b{2, 3, 4};
  bool r = std::equal(a.begin(), a.end(), b.begin(), [](int x, long y) { return x + 1 == y; });
  assert(r);
  return r;
}

// rules: SLV-213
// expect: silver: assuming std::equal, std::vector size <= 16
bool same_contents(const std::vector<int>& a, const std::vector<int>& b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end());
}

// rules: SLV-213
// expect: unchecked_length: stone: not silver (error): precondition of 'std::equal': [first2, first2 + (last1 - first1)) is a valid range
bool unchecked_length(const std::vector<int>& a, const std::vector<int>& b) {
  return std::equal(a.begin(), a.end(), b.begin());
}
