// pork-args: --silver --extra-arg=-mavx2
// SLV-255: the builtin models of summaries/x86_builtins.txt for packs,
// saturating arithmetic, min/max, multiply-add, sums of differences, byte
// shuffles, alignment and 128-bit lane permutes. Each result was taken
// from a build of the same code; the post holds, and one off is a finding.
#include <immintrin.h>
#include <pork/annotations.hpp>

typedef unsigned short pork_u16x8 __attribute__((vector_size(16)));

// A digest of the eight 16-bit lanes.
// rules: SLV-255
// expect: silver
static int digest(__m128i v) {
  pork_u16x8 x = (pork_u16x8)v;
  unsigned h = 0;
  h = h * 31u + x[0]; h = h * 31u + x[1]; h = h * 31u + x[2]; h = h * 31u + x[3];
  h = h * 31u + x[4]; h = h * 31u + x[5]; h = h * 31u + x[6]; h = h * 31u + x[7];
  return (int)(h & 0x7fffffffu);
}

#define WORDS_A _mm_setr_epi16(-32768, 32767, 1, -1, 300, -300, 255, 0)
#define WORDS_B _mm_setr_epi16(-1, 1, 32767, -32768, -200, 100, 1, -129)
#define BYTES_A _mm_setr_epi8(-128, 127, 1, -1, 100, -100, 50, 0, 7, -7, 120, -120, 3, 2, 1, 0)
#define BYTES_B _mm_setr_epi8(-1, 1, 127, -128, 100, 100, -50, 0, 9, 7, 10, -10, 33, 44, 55, 66)

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_packssdw128
int packed_words() {
  PORK_POST(int r, r == 328813857);
  return digest(_mm_packs_epi32(_mm_setr_epi32(-100000, 40000, -7, 32767), _mm_setr_epi32(32768, -32769, 5, -32768)));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_packuswb128
int packed_unsigned_bytes() {
  PORK_POST(int r, r == 1112130657);
  return digest(_mm_packus_epi16(WORDS_A, WORDS_B));
}

// rules: SLV-255
// expect: stone: not silver (error): postcondition of 'packed_bytes_off'
int packed_bytes_off() {
  PORK_POST(int r, r == 2124479619);
  return digest(_mm_packs_epi16(WORDS_A, WORDS_B));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_elementwise_add_sat
int saturated_sum() {
  PORK_POST(int r, r == 1454276318);
  return digest(_mm_adds_epu8(BYTES_A, BYTES_B));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_elementwise_sub_sat
int saturated_difference() {
  PORK_POST(int r, r == 593697309);
  return digest(_mm_subs_epi8(BYTES_A, BYTES_B));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_elementwise_min
int smallest() {
  PORK_POST(int r, r == 241872809);
  return digest(_mm_min_epi32(_mm_setr_epi32(-5, 7, -2147483647 - 1, 3), _mm_setr_epi32(4, -9, 0, 3)));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_elementwise_max
int largest() {
  PORK_POST(int r, r == 810523993);
  return digest(_mm_max_epi16(WORDS_A, WORDS_B));
}

// -32768 * -32768 twice wraps in the 32-bit lane.
// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pmaddwd128
int multiply_add_edge() {
  PORK_POST(int r, r == 725745664);
  return digest(_mm_madd_epi16(_mm_set1_epi16(-32768), _mm_set1_epi16(-32768)));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_psadbw128
int sum_of_differences() {
  PORK_POST(int r, r == 1521880290);
  return digest(_mm_sad_epu8(BYTES_A, BYTES_B));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pshufb128
int shuffled_bytes() {
  PORK_POST(int r, r == 868828675);
  return digest(_mm_shuffle_epi8(BYTES_A, _mm_setr_epi8(15, -128, 3, 3, 0, 17, -1, 8, 9, 10, 2, 1, 0x7f, 4, 5, 6)));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_palignr128
int aligned_bytes() {
  PORK_POST(int r, r == 1947668449);
  return digest(_mm_alignr_epi8(BYTES_A, BYTES_B, 5));
}

// rules: SLV-255
// expect: stone: not silver (error): postcondition of 'aligned_past_off'
int aligned_past_off() {
  PORK_POST(int r, r == 384515198);
  return digest(_mm_alignr_epi8(BYTES_A, BYTES_B, 20));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_pmovmskb256
int wide_mask() {
  PORK_POST(int r, r == -1073741819);
  return _mm256_movemask_epi8(_mm256_setr_epi8(-1, 0, -128, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                               0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -3, -4));
}

// rules: SLV-255
// expect: silver: assuming the model of __builtin_ia32_extract128i256, the model of __builtin_ia32_permti256
int swapped_halves() {
  PORK_POST(int r, r == 1619952904);
  __m256i p = _mm256_permute2x128_si256(_mm256_setr_epi64x(1, 2, 3, 4), _mm256_setr_epi64x(5, 6, 7, 8), 0x31);
  return digest(_mm256_castsi256_si128(p)) ^ digest(_mm256_extracti128_si256(p, 1));
}

// rules: SLV-255
// expect: stone: not silver (error): postcondition of 'zeroed_half_off'
int zeroed_half_off() {
  PORK_POST(int r, r == 124295830);
  __m256i p = _mm256_permute2x128_si256(_mm256_setr_epi64x(1, 2, 3, 4), _mm256_setr_epi64x(5, 6, 7, 8), 0x82);
  return digest(_mm256_castsi256_si128(p)) ^ digest(_mm256_extracti128_si256(p, 1));
}
