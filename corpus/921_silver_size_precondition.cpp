// pork-args: --silver
//
// SLV-189: a precondition that allows a span parameter at most the model's
// size (`r.size() < K` with K - 1 <= --vector-bound, at the top of a
// PORK_PRE, under && only) makes the model's bound no bound: every input it
// allows is in the proof, and the verdict is silver without a size.

// std-trust: builtin
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

// rules: SLV-189
// expect: silver: assuming type std::span
void clear_rest(std::span<std::uint8_t> r) {
  PORK_PRE(r.size() < 4);
  for (std::uint8_t& x : r) x = 0;
}

// rules: SLV-189
// expect: silver: assuming type std::span
int sum_at_most_16(std::span<const int> r) {
  PORK_PRE(!r.empty() && 16 >= r.size());
  int s = 0;
  for (int x : r) s = (s + x % 1000) % 1000;
  return s;
}

// Above the model's size a precondition is no bound; here the range-for
// goes by induction (SLV-125), with no bound at all.
// rules: SLV-189, SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int sum_below_20(std::span<const int> r) {
  PORK_PRE(r.size() < 20);
  int s = 0;
  for (int x : r) s = (s + x % 1000) % 1000;
  return s;
}

// A loop that writes the elements of a span of integers goes by induction
// too (SLV-125): no bound.
// rules: SLV-189, SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int clamp_below_20(std::span<int> r) {
  PORK_PRE(r.size() < 20);
  int s = 0;
  for (int& x : r) { x = x % 1000; s = (s + x) % 1000; }
  return s;
}

// Above the model's size a precondition is no bound. A span of bool
// written in a loop has neither model B nor induction (not every bit
// pattern is a value), so the loop is unrolled and the bound stays.
// rules: SLV-189
// expect: silver: assuming std::span size <= 16
int flip_below_20(std::span<bool> r) {
  PORK_PRE(r.size() < 20);
  int n = 0;
  for (bool& b : r) { b = !b; n += b ? 1 : 0; }
  return n;
}

// Under || the size is not bounded.
// rules: SLV-189
// expect: silver: assuming std::span size <= 16
int sum_either(std::span<const int> r, bool small) {
  PORK_PRE(r.size() < 4 || small);
  int s = 0;
  for (int x : r) s = (s + x % 1000) % 1000;
  return s;
}

// A second span without a precondition keeps the bound.
// rules: SLV-189
// expect: silver: assuming std::span size <= 16
int sum_two(std::span<const int> a, std::span<const int> b) {
  PORK_PRE(a.size() < 3);
  int s = 0;
  for (int x : a) s = (s + x % 1000) % 1000;
  for (int x : b) s = (s + x % 1000) % 1000;
  return s;
}

// Counterexample: the error at three elements is still found.
// rules: SLV-189
// expect: stone: not silver (error): division by zero
int divide_by_rest(std::span<const int> r) {
  PORK_PRE(r.size() < 4);
  int d = 10;
  for (int x : r) {
    (void)x;
    --d;
  }
  return 100 / (d - 7);
}
