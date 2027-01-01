// pork-args: --silver --extra-arg=-msse4.1
// std-trust: builtin
// STN-273, SLV-262: a field of *this is a buffer in a member function, as
// a field of a parameter m is (`m.b.data()`): implicit `b` and explicit
// `this->b`, also deeper (`this->inner.b`). A store writes the elements as
// `b[k] = v` does; in a const member function they are const.
#include <immintrin.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>

struct Inner {
  std::array<std::int32_t, 4> b{};
};

struct Kernel {
  std::array<std::uint8_t, 16> bytes{};
  Inner inner;
  int count = 0;

  // rules: STN-273, SLV-262
  // expect: silver: assuming type std::array
  void fill(std::uint8_t c) { _mm_storeu_si128((__m128i*)bytes.data(), _mm_set1_epi8(static_cast<char>(c))); }

  // rules: STN-273, SLV-262
  // expect: silver: assuming type std::array
  int first() const { return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)this->bytes.data())); }

  // rules: STN-273, SLV-262
  // expect: silver: assuming type std::array
  void set_lanes(std::size_t k, __m128i v) {
    PORK_PRE(k == 0);
    _mm_storeu_si128((__m128i*)&this->inner.b[k], v);
  }

  // One lane past the end of inner.b.
  // rules: SLV-262
  // expect: stone: not silver (error): vector store out of range
  void past(__m128i v) { _mm_storeu_si128((__m128i*)(inner.b.data() + 1), v); }

  // rules: STN-273
  // expect: not-stone: the pointer argument of '_mm_storeu_si128' has a cast that drops const from the elements (STN-273)
  void into_const(__m128i v) const { _mm_storeu_si128((__m128i*)bytes.data(), v); }

  // rules: STN-273, SLV-262
  // expect: silver: assuming type std::array
  void copy_from(const Kernel& o) { _mm_storeu_si128((__m128i*)bytes.data(), _mm_loadu_si128((const __m128i*)o.bytes.data())); }
};

// The store writes the bytes and not the next field.
// rules: STN-273, SLV-262
// expect: silver: assuming std::array::operator[], type std::array
int filled() {
  PORK_POST(int r, r == 9);
  Kernel k;
  k.count = 2;
  k.fill(7);
  return k.bytes[15] + k.count;
}

// One object as *this and as the argument: two views of one buffer.
// rules: STN-273
// expect: not-stone: may be the same object and one is changed
void copy_onto_itself(Kernel& k) { k.copy_from(k); }
