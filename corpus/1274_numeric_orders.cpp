// std-trust: builtin
// pork-args: --silver
#include <array>
#include <cassert>
#include <climits>
#include <functional>
#include <numeric>
#include <span>
#include <vector>

// rules: SLV-95
// expect: stone: not silver: arithmetic overflow
int sub(int x, int y) { return x - y; }

// rules: SLV-95
// expect: silver: assuming
void sequential() {
  const std::vector<int> a{2, 3, 5}, b{1, 2, 3};
  auto x = std::accumulate(a.begin(), a.end(), 10, std::minus<>{});
  auto y = std::accumulate(a.begin(), a.end(), 1, std::multiplies<>{});
  auto z = std::inner_product(a.begin(), a.end(), b.begin(), 0, sub, std::multiplies<>{});
  auto p = std::inner_product(a.begin(), a.end(), b.begin(), 0);
  assert(x == 0 && y == 30 && z == -23 && p == 23);
}

// rules: SLV-112
// expect: silver: assuming
void prefix() {
  const std::array<int, 3> a{7, 3, 1};
  std::array<int, 3> b{};
  auto r = std::partial_sum(a.begin(), a.end(), b.begin(), sub);
  assert(r == b.end() && b[1] == 4 && b[2] == 3);
}

// rules: SLV-175
// expect: silver: assuming
void scans() {
  const std::vector<int> a{2, 3, 1};
  std::vector<int> b(3);
  std::inclusive_scan(a.begin(), a.end(), b.begin(), std::multiplies<>{});
  assert(b[0] == 2 && b[1] == 6 && b[2] == 6);
  std::exclusive_scan(a.begin(), a.end(), b.begin(), 5, std::plus<>{});
  assert(b[0] == 5 && b[1] == 7 && b[2] == 10);
}

// rules: SLV-175
// expect: stone: not silver: assertion
void alternate_group() {
  const std::vector<int> a{9, 3, 1};
  std::vector<int> b(3);
  std::inclusive_scan(a.begin(), a.end(), b.begin(), std::minus<>{});
  assert(b[2] == 5);
}

// rules: SLV-171
// expect: stone: not silver: assertion
void alternate_order() {
  const std::vector<int> a{2, 1};
  auto r = std::reduce(a.begin(), a.end(), 0, std::minus<>{});
  assert(r == -3);
}

// rules: SLV-171
// expect: silver: assuming
void product() {
  const std::vector<int> a{2, 3};
  auto r = std::reduce(a.begin(), a.end(), 1, std::multiplies<>{});
  assert(r == 6);
}

// rules: SLV-95
// expect: silver: assuming
void factors() {
  int a = std::gcd(-42, 28);
  int b = std::lcm(6, -8);
  int z = std::lcm(7, 0);
  assert(a == 14 && b == 24 && z == 0);
}

// rules: SLV-95
// expect: stone: not silver: precondition
int magnitude() { return std::gcd(INT_MIN, 2); }

// rules: SLV-95
// expect: stone: not silver: precondition
int large() { return std::lcm(65536, 65537); }

// rules: SLV-95
// expect: silver: assuming
void middle() {
  double x = std::midpoint(1.0, 4.0);
  assert(x == 2.5);
}

// rules: SLV-134
// expect: silver: assuming
void position() {
  std::array<int, 3> a{9, 8, 7};
  auto m = std::midpoint(a.end(), a.begin());
  assert(m == a.begin() + 2);
}

// rules: SLV-175
// expect: silver: assuming
void spans() {
  const std::vector<int> a{1, 2, 4};
  std::vector<int> b(3);
  std::span<const int> src(a);
  std::span<int> dst(b);
  std::inclusive_scan(src.begin(), src.end(), dst.begin(), std::plus<>{});
  assert(dst[0] == 1 && dst[1] == 3 && dst[2] == 7);
}

// rules: STN-62
// expect: not-stone: loans
bool unrelated(std::array<int, 3>& a, std::array<int, 3>& b) {
  auto m = std::midpoint(a.begin(), b.end());
  return m == a.begin();
}

// rules: SLV-112
// expect: silver: assuming
void adjacent() {
  std::vector<int> a{8, 3, 5};
  std::adjacent_difference(a.begin(), a.end(), a.begin(), std::minus<>{});
  assert(a[0] == 8 && a[1] == -5 && a[2] == 2);
}

// rules: SLV-112
// expect: silver: assuming
void raw_prefixes() {
  const int a[] = {7, 3, 2};
  int b[3]{};
  std::partial_sum(a, a + 3, b, std::minus<>{});
  assert(b[0] == 7 && b[1] == 4 && b[2] == 2);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
void short_output() {
  int a[3]{}, b[2]{};
  std::partial_sum(a, a + 3, b);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
void overlap() {
  int a[4]{};
  std::inclusive_scan(a, a + 3, a + 1);
}
