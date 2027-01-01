// pork-args: --silver --extra-arg=-msse4.1
// SLV-255: an intrinsic is translated from its header body where it is
// called. Vector expressions in the body need nothing more; a builtin the
// body calls needs a model (summaries/x86_builtins.txt), which the
// verdict assumes.
#include <immintrin.h>
#include <pork/annotations.hpp>

// Plain vector operations in the header: no assumption.
// rules: SLV-255
// expect: silver
__m128i add(__m128i a, __m128i b) { return _mm_add_epi32(a, b); }

// rules: SLV-255
// expect: silver
__m128i equal_bytes(__m128i a, char c) { return _mm_cmpeq_epi8(a, _mm_set1_epi8(c)); }

// rules: SLV-255
// expect: silver
int low_lane(__m128i a) { return _mm_cvtsi128_si32(a); }

// The body's float division is checked per lane.
// rules: SLV-255
// expect: stone: not silver (error):
__m128 ratio(__m128 a, __m128 b) { return _mm_div_ps(a, b); }

// A byte scan: pmovmskb has a model.
// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
int find_byte(__m128i x, char c) { return _mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_set1_epi8(c))); }

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
int found_bytes() {
  PORK_POST(int r, r == 0x8005);
  __m128i x = _mm_setr_epi8(7, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7);
  return _mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_set1_epi8(7)));
}

// rules: SLV-255
// expect: stone: not silver (error): postcondition of 'wrong_bytes'
int wrong_bytes() {
  PORK_POST(int r, r == 0x8004);
  __m128i x = _mm_setr_epi8(7, 0, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7);
  return _mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_set1_epi8(7)));
}

// A horizontal sum: _mm_shuffle_epi32 is a macro over pshufd.
// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pshufd
int horizontal_sum() {
  PORK_POST(int r, r == 10);
  __m128i v = _mm_setr_epi32(1, 2, 3, 4);
  __m128i s = _mm_add_epi32(v, _mm_shuffle_epi32(v, 0x4E));
  s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1));
  return _mm_cvtsi128_si32(s);
}

// rules: SLV-255
// expect: stone: not silver (error): postcondition of 'wrong_lane'
int wrong_lane() {
  PORK_POST(int r, r == 1);
  __m128i v = _mm_setr_epi32(1, 2, 3, 4);
  return _mm_cvtsi128_si32(_mm_shuffle_epi32(v, 0x4E));
}

// A blend by mask, and a 16-bit lane out.
// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pblendvb128, the model of __builtin_ia32_vec_ext_v8hi
int blended() {
  PORK_POST(int r, r == 0x2211);
  __m128i a = _mm_set1_epi8(0x11), b = _mm_set1_epi8(0x22);
  __m128i m = _mm_setr_epi8(0, -128, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
  return _mm_extract_epi16(_mm_blendv_epi8(a, b, m), 0);
}

// A builtin without a model.
// rules: SLV-255
// expect: stone: not silver (not supported yet): Silver does not handle the x86 builtin '__builtin_ia32_pmulhw128' of the intrinsic '_mm_mulhi_epi16' yet
__m128i high_products(__m128i a, __m128i b) { return _mm_mulhi_epi16(a, b); }
