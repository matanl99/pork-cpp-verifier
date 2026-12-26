// DIA-8: a replacement that folds a step over four elements a round, then
// the rest one by one, against a reference that folds its step one element
// a round. Three loop-free facts about the steps prove the two equal for
// every length; a pair outside the forms keeps the bounded comparison.
// pork-args: --diamond
// std-trust: builtin
#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver
unsigned add_one(unsigned acc, unsigned x) { return acc + x; }

// rules: SLV-3
// expect: silver: assuming type std::span
unsigned add_four(unsigned acc, std::span<const unsigned, 4> part) {
  return acc + ((part[0] + part[1]) + (part[2] + part[3]));
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned sum(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc = add_one(acc, x);
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(sum) unsigned sum_by_fours(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = add_four(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = add_one(acc, v[k]);
  return acc;
}

// A round that adds one element twice: never Diamond, whatever proves the
// rounds.
// rules: SLV-3
// expect: silver: assuming type std::span
unsigned add_four_wrong(unsigned acc, std::span<const unsigned, 4> part) {
  return acc + ((part[0] + part[1]) + (part[2] + part[2]));
}

// rules: DIA-8
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(sum) unsigned sum_by_fours_wrong(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = add_four_wrong(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = add_one(acc, v[k]);
  return acc;
}

// Only even accumulators are reached, and the round differs for an odd one:
// the rounds are refuted, and the bounded comparison decides.
// rules: SLV-3
// expect: silver
unsigned add_twice(unsigned acc, unsigned x) { return acc + 2 * x; }

// rules: SLV-3
// expect: silver: assuming type std::span
unsigned add_twice_four(unsigned acc, std::span<const unsigned, 4> part) {
  const unsigned odd = acc % 2;
  return acc + odd + 2 * ((part[0] + part[1]) + (part[2] + part[3]));
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned twice(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc = add_twice(acc, x);
  return acc;
}

// rules: DIA-4, DIA-8
// expect: gold: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(twice) unsigned twice_by_fours(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = add_twice_four(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = add_twice(acc, v[k]);
  return acc;
}

// A remainder loop with its own counter is outside the forms: the
// comparison stays bounded.
// rules: DIA-4, DIA-8
// expect: gold: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(sum) unsigned sum_by_fours_own_rest(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = add_four(acc, v.subspan(k).first<4>());
  for (std::size_t j = k; j < v.size(); ++j) acc = add_one(acc, v[j]);
  return acc;
}
