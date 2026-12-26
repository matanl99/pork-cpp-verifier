// PORK_EQUIVALENT with a replacement that walks the span in blocks
// (k + c <= v.size()): the comparison runs the executable loop, as for
// k < v.size(), whether k is declared in the for or right before it.
// pork-args: --diamond
// std-trust: builtin
#include <cstddef>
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

// rules: DIA-4, DIA-6, SLV-125
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(sum_in_order) unsigned sum_by_fours(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned total = 0;
  std::size_t i = 0;
  for (; i + 4 <= v.size(); i += 4) total += v[i] + v[i + 1] + v[i + 2] + v[i + 3];
  for (; i < v.size(); ++i) total += v[i];
  return total;
}

// rules: DIA-4, DIA-6, SLV-125
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(sum_in_order) unsigned sum_by_twos(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned total = 0;
  std::size_t j = 0;
  for (std::size_t i = 0; i + 2 <= v.size(); i += 2) {
    total += v[i] + v[i + 1];
    j = i + 2;
  }
  for (; j < v.size(); ++j) total += v[j];
  return total;
}
