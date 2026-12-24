// pork-args: --silver
//
// SLV-124: a loop over a container stops at N + G + 1 rounds (25). A loop
// that erases as it goes is in corpus 710.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <vector>

// rules: SLV-124
// expect: silver: assuming
int total(const std::vector<int>& v) {
  int s = 0;
  for (const int x : v) s += x % 3;
  return s;
}

// A range-for with an init-statement: the statement runs once before the
// loop, over a container and over a std::array the statement declares.
// rules: SLV-124
// expect: silver: assuming
int total_scaled(const std::vector<int>& v) {
  int s = 0;
  for (int k = 2; const int x : v) s += x % 3 * k;
  return s;
}

// rules: SLV-124
// expect: silver: assuming
int sum_of_three() {
  int s = 0;
  for (std::array<int, 3> a{1, 2, 3}; const int x : a) s += x;
  return s;
}

// The error comes late in the loop and is still found.
// rules: SLV-124
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int copy_into_twenty(const std::vector<int>& v) {
  std::array<int, 20> a{};
  std::size_t k = 0;
  for (auto it = v.begin(); it != v.end(); ++it) {
    a[k] = *it;
    ++k;
  }
  return a[0];
}

// Walking the container twice needs more rounds than the limit.
// rules: SLV-124
// expect: stone: not silver: loop proof reached the unrolling limit of 25 steps (a loop over a container; raise --vector-growth)
int walk_twice(const std::vector<int>& v) {
  int s = 0;
  bool again = false;
  for (auto it = v.begin(); it != v.end();) {
    s += *it % 3;
    ++it;
    if (it == v.end() && !again) {
      it = v.begin();
      again = true;
    }
  }
  return s;
}
