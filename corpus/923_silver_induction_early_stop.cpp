// pork-args: --silver
//
// SLV-125: a counted loop whose condition has further conjuncts `&& k < F`
// (or k <= F), F a fixed bound, is proved by induction as well. The
// condition is assumed and checked whole, so 10000 rounds need neither
// --unwind nor --max-array-unwind.

// std-trust: builtin
#include <cassert>
#include <cstddef>
#include <pork/annotations.hpp>

// rules: SLV-125
// expect: silver
int next(int n, std::size_t i) {
  PORK_PRE(n == int(i) && i < 10000);
  PORK_POST(int r, r == int(i) + 1);
  return int(i) + 1;
}

// rules: SLV-125
// expect: silver
int count(std::size_t stop) {
  int n = 0;
  for (std::size_t i = 0; i < 10000 && i < stop; ++i) n = next(n, i);
  assert(n >= 0 && n <= 10000);
  assert(stop >= 10000 || n == int(stop));
  return n;
}

// rules: SLV-125
// expect: silver
int full() {
  int n = 0;
  for (std::size_t i = 0; i < 10000 && i <= 20000; ++i) n = next(n, i);
  assert(n == 10000);
  return n;
}

// Counterexample: 10001 only after all 10000 rounds.
// rules: SLV-125
// expect: stone: not silver (error): assertion 'n >= 0 && n <= 10000'
int count_bad(std::size_t stop) {
  int n = 0;
  for (std::size_t i = 0; i < 10000 && i < stop; ++i) n = next(n, i);
  if (n == 10000) n = 10001;
  assert(n >= 0 && n <= 10000);
  return n;
}

// One round past the invariant.
// rules: SLV-125
// expect: stone: not silver (error): loop invariant: the postcondition of 'next' keeps its precondition
int too_far(std::size_t stop) {
  int n = 0;
  for (std::size_t i = 0; i < 10001 && i < stop; ++i) n = next(n, i);
  return n;
}

// A conjunct that is not `k < F` leaves the loop unrolled.
// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps
int flag(bool go) {
  int n = 0;
  for (std::size_t i = 0; i < 10000 && go; ++i) n = next(n, i);
  return n;
}

// rules: SLV-125
// expect: silver
std::size_t shrink(std::size_t stop, std::size_t i) {
  PORK_PRE(i < stop);
  PORK_POST(std::size_t r, r <= stop);
  return stop > i + 1 ? stop - 1 : stop;
}

// F that the round writes leaves the loop unrolled.
// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps
std::size_t moving(std::size_t stop) {
  for (std::size_t i = 0; i < 10000 && i < stop; ++i) stop = shrink(stop, i);
  return stop;
}
