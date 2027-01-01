// pork-args: --extra-arg=-mavx2
// STN-269: the x86 intrinsics that are value operations, on the list
// summaries/intrinsics.txt, are Stone; loads, stores, processor state and
// undefined lanes are not.
#include <immintrin.h>

// A byte scan: a compare gives a mask, movemask its sign bits.
// rules: STN-269
// expect: stone
int find_byte(__m128i x, char c) { return _mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_set1_epi8(c))); }

// A horizontal sum; _mm_shuffle_epi32 is a macro over a builtin.
// rules: STN-269
// expect: stone
int horizontal_sum(__m128i v) {
  __m128i s = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x4E));
  s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1));
  return _mm_cvtsi128_si32(s);
}

// Saturating arithmetic and a blend by mask.
// rules: STN-269
// expect: stone
__m128i clamp_add(__m128i a, __m128i b, __m128i lo) {
  __m128i s = _mm_adds_epu8(a, b);
  return _mm_blendv_epi8(s, lo, _mm_cmpgt_epi8(lo, s));
}

// AVX2 (the build gives -mavx2): 256-bit lanes, a permute across halves.
// rules: STN-269
// expect: stone
__m256 swap_halves(__m256 a, __m256 b) { return _mm256_add_ps(_mm256_permute2f128_ps(a, a, 1), b); }

// rules: STN-269
// expect: stone
int low_lane(__m256i a) { return _mm256_extract_epi32(a, 0); }

// Not value operations. A load takes a position in a buffer (STN-273), not
// a pointer parameter.
// rules: STN-269, STN-273
// expect: not-stone: the pointer argument of '_mm_loadu_si128' is not a position in a buffer named directly: b.data() + k, b.data() or &b[k] for a std::span, std::array or std::vector b, also b + k or b for an array, where b is a local, a parameter or a field of one or of *this (a pointer parameter is no buffer: take a std::span) (STN-273)
__m128i load(const __m128i* p) { return _mm_loadu_si128(p); }

// A macro that is another name for a load is a load.
// rules: STN-269, STN-273
// expect: not-stone: the pointer argument of '_mm_load1_ps' is not a position in a buffer
__m128 load_alias(const float* p) { return _mm_load_ps1(p); }

// rules: STN-269
// expect: not-stone: calls the intrinsic '_mm_getcsr', which is not a value operation: it reads or writes processor state (STN-269)
unsigned control_word() { return _mm_getcsr(); }

// rules: STN-269
// expect: not-stone: calls the intrinsic '_mm_undefined_ps', which is not a value operation: its result has undefined lanes (STN-269, STN-15)
__m128 undefined_lanes() { return _mm_undefined_ps(); }

// The upper half of a 128-to-256-bit cast is unspecified.
// rules: STN-269
// expect: not-stone: calls the intrinsic '_mm256_castsi128_si256', which is not a value operation: its result has undefined lanes (STN-269, STN-15)
__m256i widen(__m128i a) { return _mm256_castsi128_si256(a); }

// rules: STN-269
// expect: not-stone: calls the intrinsic '_mm_i32gather_epi32', which is not a value operation
__m128i gather(const int* base, __m128i idx) { return _mm_i32gather_epi32(base, idx, 4); }

// rules: STN-269
// expect: not-stone: calls the builtin '__builtin_ia32_pshufd' (write the intrinsic of <immintrin.h> that names it, STN-269)
__m128i builtin_direct(__m128i v) { return (__m128i)__builtin_ia32_pshufd((__v4si)v, 0x4E); }
