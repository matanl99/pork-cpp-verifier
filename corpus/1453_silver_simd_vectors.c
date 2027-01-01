// pork-args: --silver
// STN-269 in C: vector values and value intrinsics. Silver does not
// translate them yet (planned SLV-255).
#include <emmintrin.h>

typedef int v4i __attribute__((vector_size(16)));

// rules: STN-269, SLV-255
// expect: stone: not silver (not supported yet): Silver does not handle vector values (4 lanes of int) yet
v4i add(v4i a, v4i b) { return a + b; }

// rules: STN-269, SLV-255
// expect: stone: not silver (not supported yet): Silver does not handle vector values (4 lanes of int) yet
int lane(v4i a, int k) { return a[k]; }

// rules: STN-269, SLV-255
// expect: stone: not silver (not supported yet): Silver does not handle vector values (2 lanes of long long) yet
int find_byte(__m128i x, char c) { return _mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_set1_epi8(c))); }

// rules: STN-269
// expect: not-stone: calls the intrinsic '_mm_loadu_si128', which is not a value operation
__m128i load(const __m128i* p) { return _mm_loadu_si128(p); }
