// pork-args: --gold --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned mask(std::span<const unsigned> words) {
  unsigned acc = 31u;
  for (unsigned word : words) acc &= word;
  return acc;
}

// The postcondition holds initially and after both kinds of round.
// rules: DIA-8
// expect: gold: assuming std::span size <= 16
PORK_EQUIVALENT(mask) unsigned mask_pairs(std::span<const unsigned> words) {
  PORK_POST(unsigned r, r <= 31u);
  unsigned acc = 31u;
  std::size_t k = 0;
  for (; k + 2 <= words.size(); k += 2) acc &= words[k] & words[k + 1];
  for (; k < words.size(); ++k) acc &= words[k];
  return acc;
}

// True on reachable values, but not inductive on its own. Starting
// with 33 and folding 32 gives 32. The bounded Gold proof remains.
// rules: DIA-8
// expect: gold: assuming std::span size <= 16
PORK_EQUIVALENT(mask) unsigned weak_pairs(std::span<const unsigned> words) {
  PORK_POST(unsigned r, r != 32u);
  unsigned acc = 31u;
  std::size_t k = 0;
  for (; k + 2 <= words.size(); k += 2) acc &= words[k] & words[k + 1];
  for (; k < words.size(); ++k) acc &= words[k];
  return acc;
}
