// pork-args: --diamond
// std-trust: builtin
//
// DIA-4: the other counted loops proved by induction run at most v.size()
// rounds as well, so the comparison runs them as written: the loop down
// from v.size(), k != v.size() and v.size() - k > 0 from 0, and k <
// v.size() as a while or do-while loop with the step last. A difference
// is found, an equal replacement is compared.

#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver: assuming
unsigned hash(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  for (unsigned x : v) acc = acc * 31u + x;
  return acc;
}

// rules: SLV-3
// expect: silver: assuming
unsigned total(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 4);
  unsigned acc = 0u;
  for (unsigned x : v) acc = acc + x;
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(hash) unsigned hash_backwards(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  for (std::size_t k = v.size(); k > 0; --k) acc = acc * 31u + v[k - 1];
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(hash) unsigned hash_backwards_while(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  std::size_t k = v.size();
  while (k > 0) {
    acc = acc * 31u + v[k - 1];
    --k;
  }
  return acc;
}

// rules: DIA-4
// expect: diamond: assuming
PORK_EQUIVALENT(total) unsigned total_backwards(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 4);
  unsigned acc = 0u;
  for (std::size_t k = v.size(); k > 0; --k) acc = acc + v[k - 1];
  return acc;
}

// rules: DIA-4
// expect: diamond: assuming
PORK_EQUIVALENT(hash) unsigned hash_remaining(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  for (std::size_t k = 0; v.size() - k > 0; ++k) acc = acc * 31u + v[k];
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(hash) unsigned hash_remaining_off(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  for (std::size_t k = 0; v.size() - k > 0; ++k) acc = acc * 31u + v[k] + (k == 2 ? 1u : 0u);
  return acc;
}

// rules: DIA-4
// expect: diamond: assuming
PORK_EQUIVALENT(hash) unsigned hash_until_size(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  for (std::size_t k = 0; k != v.size(); ++k) acc = acc * 31u + v[k];
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(hash) unsigned hash_until_size_off(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  for (std::size_t k = 0; k != v.size(); ++k) acc = acc * 31u + v[k] + (k == 2 ? 1u : 0u);
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(hash) unsigned hash_while_off(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  std::size_t k = 0;
  while (k < v.size()) {
    acc = acc * 31u + v[k] + (k == 2 ? 1u : 0u);
    ++k;
  }
  return acc;
}

// rules: DIA-4
// expect: diamond: assuming
PORK_EQUIVALENT(hash) unsigned hash_do(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  if (v.empty()) return acc;
  std::size_t k = 0;
  do {
    acc = acc * 31u + v[k];
    ++k;
  } while (k < v.size());
  return acc;
}

// rules: DIA-4
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(hash) unsigned hash_do_off(std::span<const unsigned> v) {
  PORK_PRE(v.size() <= 8);
  unsigned acc = 7u;
  if (v.empty()) return acc;
  std::size_t k = 0;
  do {
    acc = acc * 31u + v[k] + (k == 2 ? 1u : 0u);
    ++k;
  } while (k < v.size());
  return acc;
}
