// pork-args: --silver
//
// SLV-125: a for loop with a counter of the induction form whose round is
// statements, not a call of a step with PORK_POST, is proved by induction
// with the invariant true: a later round starts from any k of the counter's
// sequence where the condition holds and any value of the locals the round
// writes on a path that goes on to the next round. The proof is not bound
// by the number of rounds. A loop whose round writes the counter, the
// bound, or anything through a reference, a pointer or a view, is unrolled
// as before.

// std-trust: builtin
#include <cstddef>
#include <pork/annotations.hpp>
#include <span>

namespace rounds {

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int largest(std::span<const int> v) {
  int best = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    if (v[k] > best) best = v[k];
  }
  return best;
}

// A continue goes on to the next round through the step of k.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::size_t count_odd(std::span<const int> v) {
  std::size_t n = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    if (v[k] % 2 == 0) continue;
    ++n;
  }
  return n;
}

// A bound that is a parameter: unrolled, the loop needs more rounds than
// the model has.
// rules: SLV-125
// expect: silver
std::size_t last_index(std::size_t n) {
  std::size_t last = 0;
  for (std::size_t k = 0; k < n; ++k) {
    last = k;
  }
  return last;
}

// Errors the proof finds in a round that starts anywhere.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int reads_past(std::span<const int> v) {
  int s = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    s = v[k + 1];
  }
  return s;
}

// rules: SLV-125
// expect: stone: not silver (error): arithmetic overflow on signed +
int signed_sum(std::span<const int> v) {
  int s = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    s += v[k];
  }
  return s;
}

// What an earlier round wrote has any value: prev may be zero.
// rules: SLV-125
// expect: stone: not silver (error): division by zero in 100 / prev
// expect[esbmc]: stone: not silver (error): division by zero at 1324_silver_induction_round_statements.cpp:82
int divide_by_previous(std::span<const int> v) {
  int prev = 1;
  int r = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    r = 100 / prev;
    prev = v[k];
  }
  return r;
}

// Near counters: the round writes k, or writes through a reference. The
// loops are unrolled, the proof holds up to the size bound.
// rules: SLV-125
// expect: silver: assuming std::span size <= 16
int skips_in_round(std::span<const int> v) {
  int s = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    if (v[k] == 0) ++k;
    s = 1;
  }
  return s;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= 16
int through_reference(std::span<const int> v) {
  int total = 0;
  int& r = total;
  for (std::size_t k = 0; k < v.size(); ++k) {
    r = v[k];
  }
  return total;
}

// The round writes the bound: unrolled.
// rules: SLV-125
// expect: silver
std::size_t bound_written(std::size_t n) {
  std::size_t m = n;
  std::size_t c = 0;
  for (std::size_t k = 0; k < m; ++k) {
    if (k == 3) m = 2;
    c = k;
  }
  return c;
}

}  // namespace rounds
