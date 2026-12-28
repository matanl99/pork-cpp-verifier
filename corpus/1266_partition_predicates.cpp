// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <array>
#include <cassert>
#include <deque>
#include <span>
#include <vector>

// rules: SLV-95
// expect: silver
bool below(const int& n) { return n < 5; }

struct Item { int cost; int id; };
struct Affordable {
  int limit;
  // rules: SLV-95
  // expect: silver
  bool operator()(const Item& i) const { return i.cost <= limit; }
};

// rules: SLV-95
// expect: silver: assuming
void locate() {
  std::vector<int> v{2, 1, 7};
  auto cut = std::partition_point(v.begin(), v.end(), below);
  assert(cut == v.begin() + 2);
  bool ok = std::is_partitioned(v.begin(), v.end(), below);
  assert(ok);
}

// rules: SLV-95
// expect: silver: assuming
void reference() {
  std::deque<int> v{8, 4, 2};
  auto cut = std::stable_partition(v.begin(), v.end(), [](const int& n) { return n < 6; });
  assert(cut == v.begin() + 2 && v[0] == 4 && v[1] == 2);
}

// rules: SLV-95
// expect: silver: assuming
void array_cut() {
  std::array<int, 3> a{1, 8, 4};
  int threshold = 5;
  auto cut = std::partition(a.begin(), a.end(), [threshold](int n) { return n < threshold; });
  assert(cut == a.begin() + 2 && a[2] == 8);
}

// rules: SLV-95
// expect: silver: assuming
void records() {
  std::vector<Item> v{{9, 0}, {2, 1}, {2, 2}};
  std::stable_partition(v.begin(), v.end(), Affordable{3});
  assert(v[0].id == 1 && v[1].id == 2 && v[2].id == 0);
}

// rules: SLV-95
// expect: silver: assuming
void ranges() {
  std::vector<int> v{9, 2, 3};
  bool ok = std::ranges::is_partitioned(v, below);
  assert(!ok);
  std::ranges::stable_partition(v, below);
  assert(v[0] == 2 && v[1] == 3 && v[2] == 9);
  auto cut = std::ranges::partition_point(v, below);
  assert(cut == v.begin() + 2);
}

// rules: SLV-95
// expect: silver: assuming
void split() {
  std::vector<int> v{1, 6, 3}, a(2), b(1);
  std::partition_copy(v.begin(), v.end(), a.begin(), b.begin(), below);
  assert(a[0] == 1 && a[1] == 3 && b[0] == 6);
}

// rules: SLV-95
// expect: stone: not silver: precondition
void missing_space() {
  std::vector<int> v{1, 6, 3}, a(1), b(2);
  std::ranges::partition_copy(v, a.begin(), b.begin(), below);
}

// rules: SLV-95
// expect: stone: not silver: precondition
void not_partitioned() {
  std::vector<int> v{1, 6, 3};
  std::partition_point(v.begin(), v.end(), below);
}

// rules: SLV-95
// expect: silver: assuming
void span_case() {
  std::vector<int> v{6, 1, 3};
  std::span<int> s(v);
  std::stable_partition(s.begin(), s.end(), below);
  assert(s[0] == 1 && s[1] == 3 && s[2] == 6);
}
