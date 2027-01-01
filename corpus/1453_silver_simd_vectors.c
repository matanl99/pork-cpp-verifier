// pork-args: --silver
// STN-269 and SLV-255 in C: vector values and value intrinsics.
#include <emmintrin.h>

typedef int v4i __attribute__((vector_size(16)));

// rules: STN-269, SLV-255
// expect: silver
v4i add(v4i a, v4i b) { return a + b; }

// rules: STN-269, SLV-255
// expect: stone: not silver (error):
int lane(v4i a, int k) { return a[k]; }

// rules: STN-269, SLV-255
// expect: silver: assuming the model of __builtin_ia32_pmovmskb128
int find_byte(__m128i x, char c) { return _mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_set1_epi8(c))); }

// rules: STN-273
// expect: not-stone: the pointer argument of '_mm_loadu_si128' is not a position in a buffer named directly
__m128i load(const __m128i* p) { return _mm_loadu_si128(p); }
