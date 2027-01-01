// STN-273: a vector store into an array, std::array or std::vector writes
// its elements as `b[k] = v` does: they also depend on the vector and on k
// (weak: the other elements keep theirs). Into a span the flow is not
// computed, as for any write through a span parameter. tests/check_flow.py.
#include <immintrin.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <pork/annotations.hpp>

// flow: return <- x
int stored(int x) {
  std::array<std::int32_t, 4> a{};
  _mm_storeu_si128((__m128i*)a.data(), _mm_set1_epi32(x));
  return a[0];
}

// flow: a[*] <- a[*], k, v (maybe written)
void into(std::array<std::int32_t, 8>& a, int k, __m128i v) {
  PORK_PRE(k >= 0 && k <= 4);
  _mm_storeu_si128((__m128i*)&a[k], v);
}

// flow: v[*] <- v[*], x (maybe written)
void into_vector(std::vector<std::int16_t>& v, __m128i x) {
  PORK_PRE(v.size() >= 8);
  _mm_storeu_si128((__m128i*)v.data(), x);
}

// flow: not computed: parameter 's' can write elsewhere (pointer, iterator or view)
void into_span(std::span<std::uint8_t> s, __m128i v) {
  PORK_PRE(s.size() >= 16);
  _mm_storeu_si128((__m128i*)s.data(), v);
}

struct Kernel {
  std::array<std::uint8_t, 16> bytes{};
  int count = 0;

  // A field of *this is a buffer too.
  // flow: this.bytes[*] <- this.bytes[*], v (maybe written)
  void fill(__m128i v) { _mm_storeu_si128((__m128i*)bytes.data(), v); }

  // flow: return <- this.bytes[*]
  int first() const { return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)this->bytes.data())); }
};
