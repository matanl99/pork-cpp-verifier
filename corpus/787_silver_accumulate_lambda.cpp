// pork-args: --silver
// std-trust: builtin
// SLV-95: std::accumulate(first, last, init, op) with a lambda, a named
// function or std::plus as op: acc = op(acc, *it) for each element in
// order ([accumulate]).
#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <numeric>
#include <pork/annotations.hpp>
#include <vector>

// Up to 16 values, each clamped to 0..25: the fold saturates at 40.
// rules: SLV-95
// expect: silver: std::accumulate
int saturate(std::vector<int> v) {
  PORK_PRE(v.size() <= 16);
  int s = std::accumulate(v.begin(), v.end(), 0, [](int a, int b) { return std::min(40, a + std::clamp(b, 0, 25)); });
  assert(s >= 0 && s <= 40);
  return s;
}

// The cap raised to 41, the claim left at 40.
// rules: SLV-95
// expect: stone: not silver: assertion 's <= 40'
int saturate_too_high(std::vector<int> v) {
  PORK_PRE(v.size() <= 16);
  int s = std::accumulate(v.begin(), v.end(), 0, [](int a, int b) { return std::min(41, a + std::clamp(b, 0, 25)); });
  assert(s <= 40);
  return s;
}

// Without the clamp, a + b overflows before std::min caps it.
// rules: SLV-95
// expect: stone: not silver: arithmetic overflow on signed + in a + b
// expect[esbmc]: stone: not silver: arithmetic overflow on signed +
int overflow_before_cap(std::vector<int> v) {
  PORK_PRE(v.size() <= 4);
  return std::accumulate(v.begin(), v.end(), 0, [](int a, int b) { return std::min(40, a + b); });
}

// The same result as the loop it stands for, with an operation that is
// not commutative.
// rules: SLV-95
// expect: silver: std::accumulate
int same_as_loop(std::array<int, 4> v) {
  PORK_PRE(v[0] >= -100 && v[0] <= 100 && v[1] >= -100 && v[1] <= 100 && v[2] >= -100 && v[2] <= 100 &&
           v[3] >= -100 && v[3] <= 100);
  int s = std::accumulate(v.begin(), v.end(), 0, [](int a, int b) { return a - b; });
  int t = 0;
  for (int x : v) t = t - x;
  assert(s == t);
  return s;
}

// The order of the arguments: op(acc, element).
// rules: SLV-95
// expect: silver: std::accumulate
int argument_order() {
  std::array<int, 3> v{1, 2, 3};
  int s = std::accumulate(v.begin(), v.end(), 10, [](int a, int b) { return b - a; });
  assert(s == 3 - (2 - (1 - 10)));
  return s;
}

// rules: SLV-95
// expect: stone: not silver: assertion 's == 3 - (2 - (10 - 1))'
int argument_order_swapped() {
  std::array<int, 3> v{1, 2, 3};
  int s = std::accumulate(v.begin(), v.end(), 10, [](int a, int b) { return b - a; });
  assert(s == 3 - (2 - (10 - 1)));
  return s;
}

// A part of an array, through a local lambda.
// rules: SLV-95
// expect: silver: std::accumulate
int part_of_array() {
  std::array<int, 5> v{1, 2, 3, 4, 5};
  auto first = v.begin() + 1;
  auto last = v.begin() + 4;
  auto squares = [](int a, int b) { return a + b * b; };
  int s = std::accumulate(first, last, 0, squares);
  assert(s == 4 + 9 + 16);
  return s;
}

// An accumulator wider than the elements: the lambda adds in long long.
// rules: SLV-95
// expect: silver: std::accumulate
int wide_accumulator() {
  std::array<int, 3> v{2000000000, 2000000000, 2000000000};
  long long s = std::accumulate(v.begin(), v.end(), 0LL, [](long long a, int b) { return a + b; });
  assert(s == 6000000000LL);
  return 1;
}

// The result of op converted back to an int accumulator.
// rules: SLV-95
// expect: stone: not silver: integer conversion out of range
int narrowed_back() {
  std::array<long long, 2> v{1, 5000000000LL};
  return std::accumulate(v.begin(), v.end(), 0, [](long long a, long long b) { return a + b; });
}

// rules: SLV-95
// expect: silver: std::accumulate
int generic_product() {
  std::array<int, 3> v{4, 5, 6};
  int s = std::accumulate(v.begin(), v.end(), 1, [](auto a, auto b) { return a * b; });
  assert(s == 120);
  return s;
}

// One generic lambda with two instances: each call takes the one for its
// element type (sizeof(b) is 4, then 8).
// rules: SLV-95
// expect: silver: std::accumulate
int two_instances() {
  auto add_size = [](auto a, auto b) { return a + (int)sizeof(b); };
  std::array<int, 2> small{0, 0};
  std::array<long long, 2> large{0, 0};
  int s = std::accumulate(small.begin(), small.end(), 0, add_size);
  int l = std::accumulate(large.begin(), large.end(), 0, add_size);
  assert(s == 8 && l == 16);
  return s + l;
}

// rules: SLV-95
// expect: stone: not silver: cannot translate to C: std::accumulate with a lambda that captures by reference (not translated yet)
int scaled(std::array<int, 3> v) {
  PORK_PRE(v[0] >= 0 && v[0] < 100 && v[1] >= 0 && v[1] < 100 && v[2] >= 0 && v[2] < 100);
  int k = 2;
  return std::accumulate(v.begin(), v.end(), 0, [&k](int a, int b) { return a + k * b; });
}

// --- std::plus and a function by its name -------------------------------

// rules: SLV-95
// expect: silver
int halves(int a, int b) { return a / 2 + b / 2; }

// rules: SLV-95
// expect: silver
int mean_of_two(int a, int b) {
  PORK_PRE(a >= 0 && a <= 100 && b >= 0 && b <= 100);
  return (a + b) / 2;
}

// The same sum without an operation, with std::plus<int>, std::plus<> and
// a lambda; a named function gives its own.
// rules: SLV-95
// expect: silver: std::accumulate
int four_sums() {
  std::array<int, 3> v{2, 4, 6};
  int a = std::accumulate(v.begin(), v.end(), 0);
  int b = std::accumulate(v.begin(), v.end(), 0, std::plus<int>{});
  int c = std::accumulate(v.begin(), v.end(), 0, std::plus<>{});
  int d = std::accumulate(v.begin(), v.end(), 0, [](int x, int y) { return x + y; });
  int e = std::accumulate(v.begin(), v.end(), 0, halves);
  assert(a == 12 && b == 12 && c == 12 && d == 12 && e == 4);
  return a;
}

// An empty range returns init.
// rules: SLV-95
// expect: silver: std::accumulate
int empty_plus() {
  std::array<int, 3> v{2, 4, 6};
  int s = std::accumulate(v.begin(), v.begin(), 5, std::plus<int>());
  assert(s == 5);
  return s + v[0];
}

// std::plus<> adds in the common type, long long here.
// rules: SLV-95
// expect: silver: std::accumulate
long long wide_plus() {
  std::array<int, 3> v{2000000000, 2000000000, 2000000000};
  long long s = std::accumulate(v.begin(), v.end(), 0LL, std::plus<>{});
  assert(s == 6000000000LL);
  return s;
}

// std::plus<int> adds in int before the result goes back to long long.
// rules: SLV-95
// expect: stone: not silver: arithmetic overflow on signed +
long long int_plus_overflows() {
  std::array<int, 3> v{2000000000, 2000000000, 2000000000};
  return std::accumulate(v.begin(), v.end(), 0LL, std::plus<int>{});
}

// rules: SLV-95
// expect: stone: not silver: integer conversion out of range
int long_plus_narrowed() {
  std::array<long long, 2> v{1, 5000000000LL};
  return std::accumulate(v.begin(), v.end(), 0, std::plus<long long>{});
}

// The precondition of the named function holds at each step.
// rules: SLV-95
// expect: silver: std::accumulate
int means() {
  std::array<int, 3> v{10, 20, 30};
  int s = std::accumulate(v.begin(), v.end(), 0, mean_of_two);
  assert(s == 21);
  return s;
}

// It breaks first at the second call: mean_of_two(5, 200).
// rules: SLV-95
// expect: stone: not silver: precondition of 'mean_of_two'
int means_out_of_range() {
  std::array<int, 3> v{10, 200, 30};
  return std::accumulate(v.begin(), v.end(), 0, mean_of_two);
}
