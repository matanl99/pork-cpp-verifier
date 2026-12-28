// pork-args: --diamond
// std-trust: builtin
//
// DIA-4: a loop over the span bounded by a const local set to v.size() / C
// runs at most v.size() rounds, so the comparison runs it as written: a
// replacement that splits the loop in two is compared.

#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver: assuming
unsigned total(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 0u;
  for (unsigned x : v) acc = acc + x;
  return acc;
}

// rules: DIA-4
// expect: diamond: assuming
PORK_EQUIVALENT(total) unsigned total_in_halves(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 0u;
  const std::size_t h = v.size() / 2;
  for (std::size_t k = 0; k < h; ++k) acc = acc + v[k];
  for (std::size_t k = h; k < v.size(); ++k) acc = acc + v[k];
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(total) unsigned total_skips_one(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 0u;
  const std::size_t h = v.size() / 3;
  for (std::size_t k = 0; k < h; ++k) acc = acc + v[k];
  for (std::size_t k = h + 1; k < v.size(); ++k) acc = acc + v[k];
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (model limit): pork model limit: PORK_EQUIVALENT: total_bound_not_const: normal return requires an assumption-free body
PORK_EQUIVALENT(total) unsigned total_bound_not_const(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 0u;
  std::size_t h = v.size() / 2;
  for (std::size_t k = 0; k < h; ++k) acc = acc + v[k];
  for (std::size_t k = h; k < v.size(); ++k) acc = acc + v[k];
  return acc;
}
