// STN-273: a vector load reads the bytes of b from position k as `b[k]`
// does: its value depends on b's elements and on k, not on the span alone.
// tests/check_flow.py.
#include <immintrin.h>

#include <array>
#include <cstdint>
#include <span>

#include <pork/annotations.hpp>

// flow: return <- s[*]
int first(std::span<const std::int32_t> s) {
  PORK_PRE(s.size() >= 4);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)s.data()));
}

// flow: return <- k, s[*]
int at(std::span<const std::int32_t> s, std::size_t k) {
  PORK_PRE(k <= s.size() && s.size() - k >= 4);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)(s.data() + k)));
}

// flow: return <- a[*]
int whole(const std::array<std::int32_t, 4>& a) { return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)a.data())); }

// flow: return <- a[*], k
int element(const std::array<std::int32_t, 8>& a, int k) {
  PORK_PRE(k >= 0 && k <= 4);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)&a[k]));
}

// flow: return <- x
int local(int x) {
  std::array<std::int32_t, 4> a{x, 2, 3, 4};
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)a.data()));
}

// A merging load keeps the other half from its vector argument.
// flow: return <- s[*], v
long long merged(std::span<const double> s, __m128d v) {
  PORK_PRE(s.size() >= 1);
  return _mm_cvtsi128_si64(_mm_castpd_si128(_mm_loadh_pd(v, s.data())));
}
