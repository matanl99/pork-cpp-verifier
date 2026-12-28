// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <optional>
#include <span>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void order() {
  std::vector<int> digits{8, 3, 1};
  int a = std::ranges::fold_left(digits, 2, std::minus<>{});
  int b = std::ranges::fold_right(digits.begin(), digits.end(), 2, std::minus<>{});
  assert(a == -10 && b == 4);
}

// rules: SLV-95
// expect: silver: assuming
void seedless() {
  std::array<int, 3> digits{8, 3, 1};
  auto a = std::ranges::fold_left_first(digits, std::minus<>{});
  auto b = std::ranges::fold_right_last(digits, std::minus<>{});
  assert(a.value() == 4 && b.value() == 6);
}

// rules: SLV-95
// expect: silver: assuming
void empty() {
  std::vector<int> data;
  auto l = std::ranges::fold_left_first(data, std::plus<>{});
  auto r = std::ranges::fold_right_last(data, std::plus<>{});
  int x = std::ranges::fold_left(data, 7, std::plus<>{});
  assert(!l && !r && x == 7);
}

// rules: SLV-95
// expect: silver: assuming
void endpoint() {
  std::vector<int> data{7, 4};
  auto r = std::ranges::fold_left_with_iter(data, 1, std::plus<>{});
  assert(r.in == data.end() && r.value == 12);
}

// rules: SLV-95
// expect: silver: assuming
void partial() {
  std::vector<int> data{7, 4, 8};
  auto r = std::ranges::fold_left_first_with_iter(data.begin(), data.begin() + 2, std::plus<>{});
  assert(r.in == data.begin() + 2 && r.value.value() == 11);
}

// rules: SLV-95
// expect: silver: assuming
void callable() {
  std::vector<int> data{1, 5};
  int r = std::ranges::fold_right(data, 2, [](int x, int a) { return x * 10 + a; });
  assert(r == 62);
}

// rules: SLV-95
// expect: stone: not silver: assertion
void wrong_direction() {
  std::vector<int> data{8, 3, 1};
  auto r = std::ranges::fold_right_last(data, std::minus<>{});
  assert(r.value() == 4);
}

// rules: SLV-157
// expect: silver: assuming
void each() {
  std::vector<int> data{2, 4};
  int total = 0;
  std::ranges::for_each(data, [&total](int v) { total += v; });
  std::ranges::for_each(data.begin(), data.end(), [](int& v) { v *= 2; });
  std::ranges::for_each_n(data.begin(), 1, [](int& v) { v += 3; });
  assert(total == 6 && data[0] == 7 && data[1] == 8);
}

// rules: SLV-95
// expect: silver: assuming
void empty_interval() {
  std::vector<int> data{7, 4};
  auto r = std::ranges::fold_left_first_with_iter(data.begin(), data.begin(), std::plus<>{});
  assert(r.in == data.begin() && !r.value.has_value());
}

// rules: SLV-157
// expect: silver: assuming
void count_sign(bool visit) {
  std::vector<int> data{8};
  std::ranges::for_each_n(data.begin(), visit ? 1 : -1, [](int& x) { x = 1; });
  assert(data[0] == (visit ? 1 : 8));
}

// rules: SLV-157
// expect: stone: not silver: precondition
void overrun() {
  std::vector<int> data{8};
  std::ranges::for_each_n(data.begin(), 2, [](int& x) { x = 0; });
}

// rules: SLV-95
// expect: stone: not silver: arithmetic overflow
int overflow() {
  std::vector<int> data{2147483647, 1};
  return std::ranges::fold_left(data, 0, std::plus<>{});
}
