// DIA-8 with the rounds written inline: the replacement adds four elements
// of the span a round in the loop body, then the rest one by one, and the
// reference adds one a round. The loop body's own expression is the round.
// pork-args: --diamond
// std-trust: builtin
#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned sum(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc += x;
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(sum) unsigned sum_by_fours(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += (v[k] + v[k + 1]) + (v[k + 2] + v[k + 3]);
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// One element added twice: never Diamond.
// rules: DIA-8
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(sum) unsigned sum_by_fours_wrong(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += (v[k] + v[k + 1]) + (v[k + 2] + v[k + 2]);
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// A reference whose round is a step, against a replacement written
// inline: the rest's round is compared with the step (O3).
// rules: SLV-3
// expect: silver
unsigned add_xor(unsigned acc, unsigned x) { return acc ^ x; }

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned parity(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (std::size_t k = 0; k < v.size(); ++k) acc = add_xor(acc, v[k]);
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(parity) unsigned parity_by_twos(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 2 <= v.size(); k += 2) acc ^= v[k] ^ v[k + 1];
  for (; k < v.size(); ++k) acc ^= v[k];
  return acc;
}

// A round that reads the counter outside an index is outside the forms,
// and so is a rest with a counter of its own: the comparison stays
// bounded.
// rules: DIA-4, DIA-8
// expect: gold: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(sum) unsigned sum_by_fours_own_rest(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += (v[k] + v[k + 1]) + (v[k + 2] + v[k + 3]);
  for (std::size_t j = k; j < v.size(); ++j) acc += v[j];
  return acc;
}

// rules: DIA-4, DIA-8
// expect: gold: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(parity) unsigned parity_by_twos_counted(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 2 <= v.size(); k += 2) acc ^= v[k] ^ v[k + 1] ^ static_cast<unsigned>(k & 0u);
  for (; k < v.size(); ++k) acc ^= v[k];
  return acc;
}
