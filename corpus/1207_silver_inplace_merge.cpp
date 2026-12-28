// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-205: std::inplace_merge is the stable sort of [first, last) once
// both halves are sorted; the halves and the middle are its preconditions.
#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <vector>

struct Entry {
  int key;
  int tag;
};

// rules: SLV-205
// expect: silver: assuming
bool merge_array() {
  std::array<int, 5> c{1, 5, 9, 2, 3};
  std::inplace_merge(c.begin(), c.begin() + 3, c.end());
  assert(c[1] == 2 && c[4] == 9);
  return true;
}

// rules: SLV-205
// expect: silver: assuming
bool merge_vector() {
  std::vector<int> c{1, 4, 7, 2, 3, 9};
  std::inplace_merge(c.begin(), c.begin() + 3, c.end());
  assert(c[1] == 2 && c[5] == 9);
  return true;
}

// rules: SLV-205, SLV-167
// expect: silver: assuming
bool merge_descending() {
  std::vector<int> c{7, 4, 1, 9, 3, 2};
  std::inplace_merge(c.begin(), c.begin() + 3, c.end(), std::greater<>{});
  assert(c[0] == 9 && c[5] == 1);
  return true;
}

// Equivalent keys keep their order, the first half's first.
// rules: SLV-205, SLV-203
// expect: silver: assuming strict weak order
bool merge_stable() {
  std::vector<Entry> c{{1, 0}, {2, 0}, {1, 1}, {2, 1}};
  std::inplace_merge(c.begin(), c.begin() + 2, c.end(), [](const Entry& x, const Entry& y) { return x.key < y.key; });
  assert(c[0].tag == 0 && c[1].tag == 1 && c[2].tag == 0 && c[3].tag == 1);
  return true;
}

// rules: SLV-205
// expect: unsorted_half: stone: not silver (error): precondition of 'std::inplace_merge': [first, middle) and [middle, last) are sorted
bool unsorted_half() {
  std::vector<int> c{4, 1, 7, 2, 3, 9};
  std::inplace_merge(c.begin(), c.begin() + 3, c.end());
  return true;
}

// The caller's vector may have unsorted halves.
// rules: SLV-205
// expect: any_vector: stone: not silver (error): precondition of 'std::inplace_merge': [first, middle) and [middle, last) are sorted
void any_vector(std::vector<int>& c) {
  std::inplace_merge(c.begin(), c.begin() + c.size() / 2, c.end());
}

// rules: SLV-205, SLV-203
// expect: unsorted_by_comparator: stone: not silver (error): precondition of 'std::inplace_merge': [first, middle) and [middle, last) are sorted
bool unsorted_by_comparator() {
  std::vector<int> c{1, 4, 7, 9, 3, 2};
  std::inplace_merge(c.begin(), c.begin() + 3, c.end(), [](int x, int y) { return x < y; });
  return true;
}
