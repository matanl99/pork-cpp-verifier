// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <iterator>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void adjacent_only() {
  const std::vector<int> a{1, 1, 2, 1};
  std::vector<int> d{9};
  std::unique_copy(a.begin(), a.end(), std::back_inserter(d));
  assert(d.size() == 4 && d[0] == 9 && d[1] == 1 && d[2] == 2 && d[3] == 1);
}

// rules: SLV-95
// expect: silver: assuming
void exact_fit() {
  const std::vector<int> a{1, 1, 2};
  std::vector<int> d(2);
  auto end = std::unique_copy(a.begin(), a.end(), d.begin());
  assert(end == d.end());
  assert(d[0] == 1 && d[1] == 2);
}

// rules: SLV-95
// expect: silver: assuming
void filter(int x) {
  const std::vector<int> a{-1, x, 3};
  std::vector<int> d{7, 7};
  auto end = std::remove_copy_if(a.begin(), a.end(), d.begin(), [](int i) { return i < 0; });
  assert((end == d.end()) == (x >= 0));
  assert(d[0] == (x >= 0 ? x : 3));
  assert(d[1] == (x >= 0 ? 3 : 7));
}

// rules: SLV-95
// expect: silver: assuming
void no_writes() {
  const std::vector<int> empty, a{2, 2};
  std::vector<int> d;
  std::unique_copy(empty.begin(), empty.end(), d.begin());
  std::remove_copy_if(a.begin(), a.end(), std::back_inserter(d), [](int i) { return i == 2; });
  assert(d.empty());
}

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::unique_copy': destination has room
void too_short() {
  const std::vector<int> a{1, 2};
  std::vector<int> d(1);
  std::unique_copy(a.begin(), a.end(), d.begin());
}
