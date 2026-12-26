// DIA-8: a hash folded over the span one element a round, and the same
// hash four elements a round. Bitwuzla proves the rounds for every value;
// SAT does not within a short timeout.
#include <cstddef>
#include <span>

#include <pork/annotations.hpp>

unsigned mix(unsigned acc, unsigned x) { return acc * 31u + x; }

unsigned mix_four(unsigned acc, std::span<const unsigned, 4> part) {
  return acc * 923521u + part[0] * 29791u + part[1] * 961u + part[2] * 31u + part[3];
}

unsigned mix_four_wrong(unsigned acc, std::span<const unsigned, 4> part) {
  return acc * 923521u + part[0] * 29791u + part[1] * 961u + part[2] * 31u + part[2];
}

unsigned hash(std::span<const unsigned> v) {
  unsigned acc = 7;
  for (unsigned x : v) acc = mix(acc, x);
  return acc;
}

PORK_EQUIVALENT(hash)
unsigned hash_fast(std::span<const unsigned> v) {
  unsigned acc = 7;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = mix_four(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = mix(acc, v[k]);
  return acc;
}

PORK_EQUIVALENT(hash)
unsigned hash_fast_wrong(std::span<const unsigned> v) {
  unsigned acc = 7;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = mix_four_wrong(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = mix(acc, v[k]);
  return acc;
}

// The same hash with the rounds written inline.
unsigned hash_inline(std::span<const unsigned> v) {
  unsigned acc = 7;
  for (unsigned x : v) acc = acc * 31u + x;
  return acc;
}

PORK_EQUIVALENT(hash_inline)
unsigned hash_inline_fast(std::span<const unsigned> v) {
  unsigned acc = 7;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = acc * 923521u + v[k] * 29791u + v[k + 1] * 961u + v[k + 2] * 31u + v[k + 3];
  for (; k < v.size(); ++k) acc = acc * 31u + v[k];
  return acc;
}
