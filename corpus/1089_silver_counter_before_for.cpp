// pork-args: --silver
//
// SLV-125: `std::size_t k = K0; for (; <condition>; <step of k>)`, the
// counter declared right before a for loop without an init, is the while
// form: the loop is proved by induction, and k keeps its last value after
// it. A second loop that goes on from there has at most M - 1 rounds left.

#include <pork/annotations.hpp>

#include <cassert>
#include <cstddef>
#include <span>

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
unsigned add_in_fours(std::span<const unsigned> v) {
  unsigned total = 0;
  std::size_t i = 0;
  for (; i + 4 <= v.size(); i += 4) {
    unsigned front = v[i] + v[i + 1];
    unsigned back = v[i + 2] + v[i + 3];
    total += front + back;
  }
  for (; i < v.size(); ++i) total += v[i];
  return total;
}

// The value k ends with: k <= size() and fewer than 4 elements left.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::size_t whole_fours(std::span<const unsigned> v) {
  std::size_t i = 0;
  for (; i + 4 <= v.size(); i += 4) {
  }
  assert(i <= v.size() && v.size() - i < 4);
  return i;
}

// A read one past the round is found.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
unsigned one_past(std::span<const unsigned> v) {
  unsigned total = 0;
  std::size_t i = 0;
  for (; i + 4 <= v.size(); i += 4) total += v[i] + v[i + 4];
  return total;
}

// A division by zero that only a span above the model's bound reaches.
// rules: SLV-125
// expect: stone: not silver (error): division by zero
unsigned late_zero(std::span<const unsigned> v) {
  unsigned total = 0;
  std::size_t i = 0;
  for (; i + 4 <= v.size(); i += 4) total += i >= 40 ? 100 / (v[i] - v[i]) : v[i];
  return total;
}

// A statement between the declaration and the loop: not the form, the
// proof stays within the bound.
// rules: SLV-125
// expect: silver: assuming std::span size <= 16
unsigned not_right_before(std::span<const unsigned> v) {
  unsigned total = 0;
  std::size_t i = 0;
  total += 1;
  for (; i + 4 <= v.size(); i += 4) total += v[i];
  return total;
}
