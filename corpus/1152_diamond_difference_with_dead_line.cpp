// pork-args: --diamond
// std-trust: builtin
//
// DIA-2: a replacement with a line its proof never reaches is compared for
// a counterexample: a difference is reported with its inputs, an equal
// answer leaves the unreached line as the verdict.

#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver: assuming
unsigned total(std::span<const unsigned> v) {
  unsigned acc = 0u;
  for (unsigned x : v) acc = acc + x;
  return acc;
}

// rules: DIA-2
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(total) unsigned total_by_pairs_short_tail(std::span<const unsigned> v) {
  unsigned acc = 0u;
  std::size_t k = 0;
  for (; k + 2 <= v.size(); k += 2) acc = (acc + v[k]) + v[k + 1];
  for (; k + 1 < v.size(); ++k) acc = acc + v[k];
  return acc;
}

// rules: DIA-2
// expect: stone: not silver (model limit): line 36 is never reached in the proof
PORK_EQUIVALENT(total) unsigned total_with_dead_line(std::span<const unsigned> v) {
  unsigned acc = 0u;
  for (unsigned x : v) acc = acc + x;
  if (v.size() > v.size())
    acc = acc + 1u;
  return acc;
}
