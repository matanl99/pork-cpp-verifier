// PORK_EQUIVALENT with a replacement over a span that differs: the
// verdict line carries the reason and the assumptions, the
// counterexample follows on the lines after it.
// pork-args: --diamond
// std-trust: builtin
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver: assuming type std::span
unsigned sum_in_order(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned total = 0;
  for (unsigned x : v) total += x;
  return total;
}

// rules: DIA-4, DIA-6
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results; assuming type std::span
PORK_EQUIVALENT(sum_in_order) unsigned plus_one(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned total = 0;
  for (unsigned x : v) total += x + 1;
  return total;
}
