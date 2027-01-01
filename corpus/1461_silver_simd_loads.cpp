// pork-args: --silver --extra-arg=-msse4.1
// STN-273, SLV-262: vector loads at a position in a std::span
// or array named directly. Stone reads the buffer as b[k]; Silver proves the
// bytes are inside it and copies them as the instruction reads them.
#include <immintrin.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <pork/annotations.hpp>

// All sixteen bytes of a and b equal.
// rules: STN-269
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
static bool same(__m128i a, __m128i b) { return _mm_movemask_epi8(_mm_cmpeq_epi8(a, b)) == 0xFFFF; }

// The first position of c: sixteen bytes at a time past those without it,
// then one by one.
// rules: STN-273, SLV-262
// expect: silver: assuming std::span size <= 16, the model of __builtin_ia32_pmovmskb128
int find_byte(std::span<const std::uint8_t> s, std::uint8_t c) {
  std::size_t i = 0;
  __m128i needle = _mm_set1_epi8(static_cast<char>(c));
  for (; i + 16 <= s.size(); i += 16) {
    __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s.data() + i));
    if (_mm_movemask_epi8(_mm_cmpeq_epi8(v, needle)) != 0) break;
  }
  for (; i < s.size(); ++i)
    if (s[i] == c) return static_cast<int>(i);
  return -1;
}

// `i < s.size()` lets the last load run past the end.
// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int masks_past_end(std::span<const std::uint8_t> s) {
  int n = 0;
  for (std::size_t i = 0; i < s.size(); i += 16) n += _mm_movemask_epi8(_mm_loadu_si128((const __m128i*)(s.data() + i)));
  return n;
}

// `s.size() - 16` wraps for a span shorter than 16.
// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int masks_wrapped(std::span<const std::uint8_t> s) {
  int n = 0;
  for (std::size_t i = 0; i <= s.size() - 16; i += 16) n += _mm_movemask_epi8(_mm_loadu_si128((const __m128i*)&s[i]));
  return n;
}

// rules: STN-273, SLV-262
// expect: silver
int upper_half() {
  PORK_POST(int r, r == 5);
  std::array<std::int32_t, 8> a{1, 2, 3, 4, 5, 6, 7, 8};
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)&a[4]));
}

// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int one_past() {
  std::array<std::int32_t, 8> a{1, 2, 3, 4, 5, 6, 7, 8};
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)(a.data() + 5)));
}

// rules: STN-273, SLV-262
// expect: silver
int from_array() {
  PORK_POST(int r, r == 9);
  int a[4] = {9, 8, 7, 6};
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)a));
}

// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int from_array_past() {
  int a[4] = {9, 8, 7, 6};
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)(a + 1)));
}

// An index wider than 64 bits is checked in its own width: 2^64 is not 0.
// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int wide_index() {
  int a[4] = {9, 8, 7, 6};
  unsigned __int128 k = static_cast<unsigned __int128>(1) << 64;
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)(a + k)));
}

// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int wide_negative_index() {
  int a[4] = {9, 8, 7, 6};
  __int128 k = -(static_cast<__int128>(1) << 64);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)(a + k)));
}

// Four bytes into the low lane, the others zero.
// rules: STN-273, SLV-262
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
bool low_lane() {
  PORK_POST(bool r, r);
  std::array<std::uint8_t, 5> a{1, 2, 3, 4, 5};
  return same(_mm_loadu_si32(a.data() + 1), _mm_setr_epi32(0x05040302, 0, 0, 0));
}

// One float in every lane.
// rules: STN-273, SLV-262
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
bool every_lane() {
  PORK_POST(bool r, r);
  std::array<float, 1> f{2.5f};
  return same(_mm_castps_si128(_mm_load1_ps(f.data())), _mm_castps_si128(_mm_set1_ps(2.5f)));
}

// The high double from the buffer, the low one kept.
// rules: STN-273, SLV-262
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
bool high_double() {
  PORK_POST(bool r, r);
  std::array<double, 1> d{7.0};
  return same(_mm_castpd_si128(_mm_loadh_pd(_mm_set1_pd(1.0), d.data())), _mm_castpd_si128(_mm_setr_pd(1.0, 7.0)));
}

// Lanes of float from a buffer of integers: the bytes, reinterpreted.
// rules: STN-273, SLV-262
// expect: silver
int float_lanes_of_ints() {
  PORK_POST(int r, r == 0x3f800000);
  std::array<std::int32_t, 4> a{0x3f800000, 0, 0, 0};
  return _mm_cvtsi128_si32(_mm_castps_si128(_mm_loadu_ps((const float*)a.data())));
}

// rules: STN-273
// expect: not-stone: calls the intrinsic '_mm_load_si128', which requires an aligned address, which is not known for a buffer's data (write '_mm_loadu_si128') (STN-273)
int aligned_load(std::span<const std::uint8_t> s) {
  PORK_PRE(s.size() >= 16);
  return _mm_cvtsi128_si32(_mm_load_si128((const __m128i*)s.data()));
}

// rules: STN-273
// expect: not-stone: the pointer argument of '_mm_loadu_ps' is not a position in a buffer named directly: b.data() + k, b.data() or &b[k] for a std::span or std::array b, also b + k or b for an array (a pointer parameter is no buffer: take a std::span) (STN-273)
float from_pointer(const float* p) { return _mm_cvtss_f32(_mm_loadu_ps(p)); }

// rules: STN-273
// expect: not-stone: the intrinsic '_mm_loadu_si32' reads 4 bytes, not a whole number of elements of double (STN-273)
int half_a_double(std::span<const double> s) {
  PORK_PRE(s.size() >= 1);
  return _mm_cvtsi128_si32(_mm_loadu_si32(s.data()));
}

// rules: STN-273
// expect: not-stone: the pointer argument of '_mm_loadu_si128' is in a buffer of long double (the elements shall be an integer type other than bool, std::byte, float or double, not volatile) (STN-273)
int long_doubles(std::span<const long double> s) {
  PORK_PRE(s.size() >= 1);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)s.data()));
}

// rules: STN-273
// expect: not-stone: the pointer argument of '_mm_loadu_si128' has a cast that drops const from the elements (STN-273)
int dropped_const(std::span<const std::uint8_t> s) {
  PORK_PRE(s.size() >= 16);
  return _mm_cvtsi128_si32(_mm_loadu_si128((__m128i*)s.data()));
}

// rules: STN-273
// expect: not-stone: calls the intrinsic '_mm_storeu_si128', a store into a buffer (stores at a position are a later step of STN-273)
int store_bytes(__m128i v) {
  std::array<std::uint8_t, 16> a{};
  _mm_storeu_si128((__m128i*)a.data(), v);
  return a[0];
}
