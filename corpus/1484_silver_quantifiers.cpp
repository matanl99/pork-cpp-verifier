// pork-args: --silver
//
// All zeros satisfy the precondition. Checking every element takes more
// than the default 64 steps, so the self-test cannot reach its witness.
//
// std-trust: builtin

#include <pork/annotations.hpp>

#include <algorithm>
#include <array>

using Big = std::array<int, 256>;

// rules: SLV-17
// expect: silver
static bool small(int x) { return x >= 0 && x < 16; }

// rules: SLV-20, SLV-81
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps (raise --unwind)
int pick_any(const Big& a, const std::array<int, 16>& table) {
  PORK_PRE(std::all_of(a.begin(), a.end(), small));
  return table[static_cast<unsigned>(a[255])];
}

// rules: SLV-20
// expect: stone: not silver (contradiction): preconditions can never hold
int impossible(int x) {
  PORK_PRE(x > 5);
  PORK_PRE(x < 3);
  return x;
}
