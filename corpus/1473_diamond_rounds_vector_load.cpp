// DIA-8: the block step q may read its part with one vector load of the
// whole part, at part.data() or &part[0], of exactly C * sizeof(T) bytes:
// its result still depends on the values of the elements, not on where
// they are, so the pair is compared by rounds for every length. A load of
// less than the part is outside the form, and the bounded comparison
// decides.
// pork-args: --diamond --extra-arg=-msse2
// std-trust: builtin
#include <immintrin.h>
#include <cstddef>
#include <cstdint>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver
std::uint32_t add(std::uint32_t acc, std::uint32_t x) { return acc + x; }

// rules: SLV-262
// expect: silver: assuming the model of __builtin_ia32_pshufd, type std::span
std::uint32_t add_four(std::uint32_t acc, std::span<const std::uint32_t, 4> part) {
  __m128i v = _mm_loadu_si128((const __m128i*)part.data());
  __m128i h = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x4E));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  return acc + static_cast<std::uint32_t>(_mm_cvtsi128_si32(h));
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
std::uint32_t sum_ref(std::span<const std::uint32_t> v) {
  std::uint32_t acc = 0;
  for (std::uint32_t x : v) acc = add(acc, x);
  return acc;
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, the model of __builtin_ia32_pshufd, type std::span
PORK_EQUIVALENT(sum_ref) std::uint32_t sum_simd(std::span<const std::uint32_t> v) {
  std::uint32_t acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = add_four(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = add(acc, v[k]);
  return acc;
}

// The same with &part[0] as the position.
// rules: SLV-262
// expect: silver: assuming the model of __builtin_ia32_pshufd, type std::span
std::uint32_t add_four_at(std::uint32_t acc, std::span<const std::uint32_t, 4> part) {
  __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&part[0]));
  __m128i h = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x4E));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  return acc + static_cast<std::uint32_t>(_mm_cvtsi128_si32(h));
}

// rules: DIA-8
// expect: diamond: assuming std::span size <= PTRDIFF_MAX / element size, the model of __builtin_ia32_pshufd, type std::span
PORK_EQUIVALENT(sum_ref) std::uint32_t sum_at(std::span<const std::uint32_t> v) {
  std::uint32_t acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = add_four_at(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = add(acc, v[k]);
  return acc;
}

// A 128-bit load of an eight-element part reads half of it: not the
// form, and the bounded comparison finds the difference.
// rules: SLV-262
// expect: silver: assuming the model of __builtin_ia32_pshufd, type std::span
std::uint32_t add_half(std::uint32_t acc, std::span<const std::uint32_t, 8> part) {
  __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(part.data()));
  __m128i h = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x4E));
  h = _mm_add_epi32(h, _mm_shuffle_epi32(h, 0xB1));
  return acc + static_cast<std::uint32_t>(_mm_cvtsi128_si32(h));
}

// rules: DIA-8
// expect: stone: not silver (error): PORK_EQUIVALENT: different observable results
PORK_EQUIVALENT(sum_ref) std::uint32_t sum_halves(std::span<const std::uint32_t> v) {
  std::uint32_t acc = 0;
  std::size_t k = 0;
  for (; k + 8 <= v.size(); k += 8) acc = add_half(acc, v.subspan(k).first<8>());
  for (; k < v.size(); ++k) acc = add(acc, v[k]);
  return acc;
}
