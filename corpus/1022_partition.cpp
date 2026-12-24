// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void stable() {
  std::vector<int> v{3, 4, 1, 2};
  auto mid = std::stable_partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
  assert(mid == v.begin() + 2);
  assert(v[0] == 4 && v[1] == 2 && v[2] == 3 && v[3] == 1);
}

// rules: SLV-95
// expect: silver: assuming
void any_order() {
  std::vector<int> v{3, 4, 1, 2};
  auto mid = std::partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
  assert(mid == v.begin() + 2);
  assert((v[0] == 4 && v[1] == 2) || (v[0] == 2 && v[1] == 4));
  assert((v[2] == 3 && v[3] == 1) || (v[2] == 1 && v[3] == 3));
}

// rules: SLV-95
// expect: silver: assuming
void boundaries() {
  std::vector<int> a{1, 2}, b;
  auto all = std::partition(a.begin(), a.end(), [](int x) { return x > 0; });
  assert(all == a.end());
  auto none = std::stable_partition(a.begin(), a.end(), [](int x) { return x < 0; });
  assert(none == a.begin());
  auto empty = std::partition(b.begin(), b.end(), [](int x) { return x == 0; });
  assert(empty == b.end());
}

// rules: SLV-95
// expect: stone: not silver: assertion
void not_stable() {
  std::vector<int> v{3, 4, 1, 2};
  std::partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
  assert(v[0] == 4);
}

// rules: SLV-95
// expect: stone: not silver: assertion
void other_group() {
  std::vector<int> v{3, 4, 1, 2};
  std::partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
  assert(v[2] == 3);
}
