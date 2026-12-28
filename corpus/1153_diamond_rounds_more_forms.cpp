// DIA-8 with more spellings of the same loop: a plain replacement (one
// element a round), an index step `k += 1`, a choice `?:` for the step
// the reference calls, and the locals of a by-two round calling the step.
// pork-args: --diamond
// std-trust: builtin
#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned total(std::span<const unsigned> v) {
  unsigned acc = 0u;
  for (unsigned x : v) acc = acc + x;
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(total) unsigned total_step_by_one(std::span<const unsigned> v) {
  unsigned acc = 0u;
  for (std::size_t k = 0; k < v.size(); k += 1) acc = acc + v[k];
  return acc;
}

// rules: DIA-8
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(total) unsigned total_starts_at_one(std::span<const unsigned> v) {
  unsigned acc = 1u;
  for (unsigned x : v) acc = acc + x;
  return acc;
}

// rules: SLV-3
// expect: silver
unsigned lower(unsigned a, unsigned x) { return x < a ? x : a; }

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned least(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  for (unsigned x : v) acc = lower(acc, x);
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(least) unsigned least_by_choice(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  for (unsigned x : v) acc = x < acc ? x : acc;
  return acc;
}

// rules: DIA-8
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(least) unsigned greatest_by_choice(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  for (unsigned x : v) acc = x > acc ? x : acc;
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(least) unsigned least_by_twos(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  std::size_t k = 0;
  for (; k + 2 <= v.size(); k += 2) {
    const unsigned first = lower(acc, v[k]);
    acc = lower(first, v[k + 1]);
  }
  for (; k < v.size(); ++k) acc = lower(acc, v[k]);
  return acc;
}
