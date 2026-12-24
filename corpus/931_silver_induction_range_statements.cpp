// pork-args: --silver
//
// SLV-125: a range-for over a sequence whose round is statements, not a
// call of a step with PORK_POST, is proved by induction as the counted for
// loop: a later round starts at any element and any value of the locals
// the round writes (the preconditions of the steps it calls with them are
// the invariant, SLV-156). The element is a value or a const reference; a
// reference that may write, or a round that writes the sequence, keeps the
// loop unrolled.

// std-trust: builtin
#include <cstddef>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace range_rounds {

// rules: SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int largest(const std::vector<int>& v) {
  int best = 0;
  for (int x : v) {
    if (x > best) best = x;
  }
  return best;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::size_t count_odd(std::span<const int> v) {
  std::size_t n = 0;
  for (const int& x : v) {
    if (x % 2 == 0) continue;
    ++n;
  }
  return n;
}

// rules: SLV-125
// expect: stone: not silver (error): arithmetic overflow on signed +
int signed_sum(std::span<const int> v) {
  int s = 0;
  for (int x : v) s += x;
  return s;
}

// rules: SLV-125
// expect: stone: not silver (error): division by zero in 100 / prev
// expect[esbmc]: stone: not silver (error): division by zero at 931_silver_induction_range_statements.cpp:55
int divide_by_previous(std::span<const int> v) {
  int prev = 1;
  int r = 0;
  for (int x : v) {
    r = 100 / prev;
    prev = x;
  }
  return r;
}

// The round writes the sequence: unrolled.
// rules: SLV-125
// expect: silver: assuming std::vector size <= 16
std::size_t writes_sequence(std::vector<int> v) {
  std::size_t n = 0;
  for (int x : v) {
    if (x == 3) v[0] = 1;
    n = 1;
  }
  return n;
}

// A reference that may write the elements: unrolled.
// rules: SLV-125
// expect: silver: assuming std::vector size <= 16
int clear_all(std::vector<int>& v) {
  int last = 0;
  for (int& x : v) {
    last = 1;
    x = 0;
  }
  return last;
}

}  // namespace range_rounds
