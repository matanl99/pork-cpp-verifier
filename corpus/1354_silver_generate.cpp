// pork-args: --silver --no-warnings
// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>
#include <stdexcept>
#include <vector>

// rules: SLV-217
// expect: silver
int value() { return 12; }

// rules: SLV-217
// expect: silver: assuming
int all() {
  std::array<int, 3> a{};
  std::generate(a.begin(), a.end(), [] { return 8; });
  assert(a[0] == 8 && a[2] == 8);
  return a[1];
}

// rules: SLV-217
// expect: stone: not silver (error): assertion
int wrong() {
  int a[2]{};
  std::generate(a, a + 2, value);
  assert(a[1] == 1);
  return a[0];
}

// rules: SLV-217
// expect: silver: assuming
int prefix(int n) {
  if (n < -1 || n > 2) return 0;
  std::array<int, 4> a{};
  std::generate_n(a.begin() + 1, n, value);
  assert(a[0] == 0 && a[3] == 0);
  assert(a[1] == (n > 0 ? 12 : 0));
  return a[2];
}

// rules: SLV-217
// expect: stone: not silver (error): precondition of 'std::generate_n'
int too_many(int n) {
  std::array<int, 2> a{};
  if (n < 0 || n > 3) return 0;
  std::generate_n(a.begin(), n, [] { return 3; });
  return a[1];
}

// rules: SLV-217
// expect: silver: assuming
int whole(int x) {
  std::array<int, 3> a{};
  std::ranges::generate(a, [x] { return x; });
  assert(a[1] == x);
  return a[2];
}

// rules: SLV-217
// expect: silver: assuming
int pair_form() {
  int a[3]{};
  std::ranges::generate(a + 1, a + 3, value);
  assert(a[0] == 0 && a[2] == 12);
  return a[1];
}

// rules: SLV-217
// expect: silver: assuming
int counted() {
  std::array<int, 3> a{};
  std::ranges::generate_n(a.begin(), 2, [] { return 5; });
  assert(a[0] == 5 && a[1] == 5 && a[2] == 0);
  return a[0];
}

// rules: SLV-217
// expect: silver: assuming
int pointer() {
  int a[2]{};
  auto f = &value;
  std::generate_n(a, 2, f);
  assert(a[1] == 12);
  return a[0];
}

// rules: SLV-217, STN-40
// expect: silver: assuming
unsigned state(unsigned seed) {
  std::array<unsigned, 3> a{};
  std::generate(a.begin(), a.end(), [x = 2u, seed]() mutable {
    ++x;
    return x ^ seed;
  });
  assert((a[0] ^ seed) == 3 && (a[2] ^ seed) <= 5 && (a[2] ^ seed) >= 3);
  return a[2];
}

// A copy can start again at the initial state.
// rules: SLV-217, STN-40
// expect: stone: not silver (error): assertion
unsigned copies() {
  std::array<unsigned, 2> a{};
  std::generate_n(a.begin(), 2, [x = 0u]() mutable { return ++x; });
  assert(a[1] == 2);
  return a[1];
}

// rules: SLV-217, SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int throwing(bool bad) {
  std::array<int, 2> a{};
  std::generate(a.begin(), a.end(), [bad] {
    if (bad) throw std::out_of_range("draw");
    return 3;
  });
  return a[0];
}

// rules: SLV-217
// expect: silver: assuming
int none() {
  std::array<int, 2> a{};
  std::generate_n(a.begin(), -1, []() -> int { throw std::out_of_range("empty"); });
  assert(a[1] == 0);
  return a[0];
}

// rules: SLV-217
// expect: silver: assuming
int dynamic() {
  std::vector<int> a{1, 2};
  std::generate(a.begin(), a.end(), value);
  assert(a[0] == 12 && a[1] == 12);
  return a[0];
}

// The second invocation can see the first invocation's state.
// rules: SLV-217, STN-40, SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
unsigned later() {
  std::array<unsigned, 3> a{};
  std::generate(a.begin(), a.end(), [k = 0u]() mutable {
    if (++k == 2) throw std::out_of_range("second");
    return k;
  });
  return a[0];
}

// Both captures come from one copy.
// rules: SLV-217, STN-40
// expect: silver: assuming
int correlated() {
  int a[3]{};
  std::generate(a, a + 3, [low = 0, high = 8]() mutable {
    ++low;
    ++high;
    return high - low;
  });
  assert(a[0] == 8 && a[2] == 8);
  return a[1];
}

// rules: SLV-217
// expect: stone: not silver (error): precondition of 'std::ranges::generate_n'
int offset(int n) {
  std::array<int, 3> a{};
  if (n < 0 || n > 3) return 0;
  std::ranges::generate_n(a.begin() + 1, n, value);
  return a[1];
}

// rules: SLV-217
// expect: silver: assuming
int wide() {
  std::array<int, 33> a{};
  std::ranges::generate(a, value);
  assert(a[32] == 12);
  return a[0];
}
