// pork-args: --silver
//
// SLV-125: PORK_LOOP_INVARIANT(c), the first statement of a loop body,
// states what holds at the start of every round. Silver checks it when a
// round starts and, in a round of statements proved by induction, assumes
// it where a later round starts and checks it when a round goes on. What
// follows from it after the loop holds for any length. It is never assumed
// without that check: a wrong start, a branch that breaks it and an
// invariant that never holds are findings.

// std-trust: builtin
#include <cassert>
#include <cstddef>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

namespace loop_invariant {

// rules: SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int lift(const std::vector<int>& commands) {
  int floor = 1;
  for (int cmd : commands) {
    PORK_LOOP_INVARIANT(floor >= 1 && floor <= 8);
    if (cmd == 1 && floor < 8) ++floor;
    if (cmd == -1 && floor > 1) --floor;
  }
  assert(floor >= 1 && floor <= 8);
  return floor;
}

// Without the invariant: unrolled within the model.
// rules: SLV-125
// expect: silver: assuming std::vector size <= 16
int lift_plain(const std::vector<int>& commands) {
  int floor = 1;
  for (int cmd : commands) {
    if (cmd == 1 && floor < 8) ++floor;
    if (cmd == -1 && floor > 1) --floor;
  }
  assert(floor >= 1 && floor <= 8);
  return floor;
}

// rules: SLV-125
// expect: stone: not silver (error): loop invariant: PORK_LOOP_INVARIANT holds at the start of every round
int lift_bad_start(const std::vector<int>& commands) {
  int floor = 0;
  for (int cmd : commands) {
    PORK_LOOP_INVARIANT(floor >= 1 && floor <= 8);
    if (cmd == 1 && floor < 8) ++floor;
    if (cmd == -1 && floor > 1) --floor;
  }
  return floor;
}

// rules: SLV-125
// expect: stone: not silver (error): loop invariant: PORK_LOOP_INVARIANT holds at the start of every round
int lift_over(const std::vector<int>& commands) {
  int floor = 1;
  for (int cmd : commands) {
    PORK_LOOP_INVARIANT(floor >= 1 && floor <= 8);
    if (cmd == 1 && floor <= 8) ++floor;
    if (cmd == -1 && floor > 1) --floor;
  }
  return floor;
}

// rules: SLV-125
// expect: stone: not silver (error): loop invariant: PORK_LOOP_INVARIANT holds at the start of every round
int never_holds(const std::vector<int>& commands) {
  int n = 1;
  for (int cmd : commands) {
    PORK_LOOP_INVARIANT(false);
    if (cmd == 1 && n < 100) ++n;
  }
  return n;
}

// rules: SLV-125
// expect: stone: not silver (not supported yet): Silver does not handle PORK_LOOP_INVARIANT other than as the first statement of a loop body
int lift_later(const std::vector<int>& commands) {
  int floor = 1;
  for (int cmd : commands) {
    if (cmd == 1 && floor < 8) ++floor;
    PORK_LOOP_INVARIANT(floor >= 1 && floor <= 8);
  }
  return floor;
}

// A counted loop, the counter in the invariant.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int count_ones(std::span<const int> v) {
  PORK_PRE(v.size() <= 1000000);
  int ones = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    PORK_LOOP_INVARIANT(ones >= 0 && static_cast<std::size_t>(ones) <= k);
    if (v[k] == 1) ++ones;
  }
  return ones;
}

// The same without the bound on the size: ++ones may overflow.
// rules: SLV-125
// expect: stone: not silver (error)
int count_ones_any(std::span<const int> v) {
  int ones = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    PORK_LOOP_INVARIANT(ones >= 0 && static_cast<std::size_t>(ones) <= k);
    if (v[k] == 1) ++ones;
  }
  return ones;
}

// A while loop is unrolled; the invariant is checked at each round.
// rules: SLV-125
// expect: silver
int halve(int n) {
  PORK_PRE(n >= 0 && n < 1000);
  while (n > 1) {
    PORK_LOOP_INVARIANT(n > 1);
    n = n / 2;
  }
  return n;
}

// rules: SLV-125
// expect: stone: not silver (error): loop invariant: PORK_LOOP_INVARIANT holds at the start of every round
int halve_wrong(int n) {
  PORK_PRE(n >= 0 && n < 1000);
  while (n > 1) {
    PORK_LOOP_INVARIANT(n > 2);
    n = n / 2;
  }
  return n;
}

}  // namespace loop_invariant
