// pork-args: --silver --extra-arg=-mavx2
// std-trust: builtin
// STN-273, SLV-262: vector stores at a position in a buffer, and loads and
// stores with a std::vector or a field as the buffer. A store writes the
// elements as `b[k] = v` does; Silver proves the bytes are inside the
// buffer and copies them as the instruction writes them.
#include <immintrin.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <thread>
#include <vector>
#include <pork/annotations.hpp>

// Eight lanes into a local std::array.
// rules: STN-273, SLV-262
// expect: silver: assuming std::array::operator[], type std::array
int whole_store() {
  PORK_POST(int r, r == 9);
  std::array<std::int32_t, 8> a{};
  _mm256_storeu_si256((__m256i*)a.data(), _mm256_setr_epi32(1, 2, 3, 4, 5, 6, 7, 8));
  return a[0] + a[7];
}

// Sixteen bytes at position k of a span, inside it by the precondition.
// rules: STN-273, SLV-262
// expect: silver: assuming std::span size <= 16, type std::span
void store_at(std::span<std::uint8_t> s, std::size_t k, __m128i v) {
  PORK_PRE(k <= s.size() && s.size() - k >= 16);
  _mm_storeu_si128((__m128i*)(s.data() + k), v);
}

// Without it, k + 16 may be past the end.
// rules: SLV-262
// expect: stone: not silver (error): vector store out of range
void store_unchecked(std::span<std::uint8_t> s, std::size_t k, __m128i v) {
  PORK_PRE(k <= s.size());
  _mm_storeu_si128((__m128i*)(s.data() + k), v);
}

// Four lanes from the second element of four: one past the end.
// rules: SLV-262
// expect: stone: not silver (error): vector store out of range
int store_past() {
  std::array<std::int32_t, 4> a{};
  _mm_storeu_si128((__m128i*)&a[1], _mm_set1_epi32(1));
  return a[0];
}

// The high double into the last element of an array, the first kept.
// rules: STN-273, SLV-262
// expect: silver
bool store_high() {
  PORK_POST(bool r, r);
  double d[2] = {3.0, 0.0};
  _mm_storeh_pd(d + 1, _mm_setr_pd(1.0, 7.0));
  return d[0] == 3.0 && d[1] == 7.0;
}

// One float, the low lane, into the last element.
// rules: STN-273, SLV-262
// expect: silver
bool store_low() {
  PORK_POST(bool r, r);
  float f[3] = {};
  _mm_store_ss(f + 2, _mm_setr_ps(2.5f, 1.0f, 1.0f, 1.0f));
  return f[0] == 0.0f && f[1] == 0.0f && f[2] == 2.5f;
}

// An array named as the position, decayed, with and without a cast, and
// at b + k; also an array parameter and a field.
// rules: STN-273, SLV-262
// expect: silver
int decayed_array(__m128i v) {
  PORK_POST(int r, r == 0x01010101);
  std::uint32_t l[4] = {0, 0, 0, 0};
  _mm_storeu_si128((__m128i*)l, _mm_set1_epi8(1));
  _mm_storeu_si128(reinterpret_cast<__m128i*>(l), _mm_set1_epi8(1));
  (void)v;
  return static_cast<int>(l[3]);
}

// rules: STN-273, SLV-262
// expect: silver
bool decayed_floats() {
  PORK_POST(bool r, r);
  float f[8] = {};
  _mm_storeu_ps(f + 4, _mm_set1_ps(2.0f));
  _mm_storeu_ps(f, _mm_set1_ps(1.0f));
  return f[0] == 1.0f && f[7] == 2.0f;
}

// rules: STN-273, SLV-262
// expect: silver
void into_array_parameter(std::int32_t (&a)[4], __m128i v) { _mm_storeu_si128((__m128i*)a, v); }

// The store through a decayed array writes it: one array as both
// arguments is two views of it.
// rules: STN-273, SLV-262
// expect: silver
void copy_arrays(std::int32_t (&to)[4], const std::int32_t (&from)[4]) {
  _mm_storeu_si128((__m128i*)to, _mm_loadu_si128((const __m128i*)from));
}

// rules: STN-273
// expect: not-stone: may be the same object and one is changed
void array_onto_itself(std::int32_t (&a)[4]) { copy_arrays(a, a); }

struct Lanes {
  std::int32_t l[4];
};

// rules: STN-273, SLV-262
// expect: silver
void into_array_field(Lanes& x, __m128i v) { _mm_storeu_si128((__m128i*)x.l, v); }

// A std::vector is a buffer of its size at the call.
// rules: STN-273, SLV-262
// expect: silver: assuming std::vector size <= 16, std::vector::size, type std::allocator, type std::vector
void into_vector(std::vector<std::int16_t>& v, __m128i x) {
  PORK_PRE(v.size() >= 8);
  _mm_storeu_si128((__m128i*)v.data(), x);
}

// rules: STN-273, SLV-262
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size, std::vector::size, type std::allocator, type std::vector
int from_vector(const std::vector<std::int32_t>& v, std::size_t k) {
  PORK_PRE(k < v.size() && v.size() - k >= 4);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)&v[k]));
}

// rules: SLV-262
// expect: stone: not silver (error): vector load out of range
int from_short_vector(const std::vector<std::int32_t>& v) {
  PORK_PRE(v.size() >= 3);
  return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)v.data()));
}

struct Block {
  std::array<std::uint8_t, 16> bytes;
  int count;
};

// A field of a local is a buffer: the store writes it and not the next one.
// rules: STN-273, SLV-262
// expect: silver: assuming std::array::operator[], type std::array
int field_store() {
  PORK_POST(int r, r == 4);
  Block b{{}, 3};
  _mm_storeu_si128((__m128i*)b.bytes.data(), _mm_set1_epi8(1));
  return b.bytes[15] + b.count;
}

// And of a parameter.
// rules: STN-273, SLV-262
// expect: silver: assuming type std::array
int field_load(const Block& b) { return _mm_cvtsi128_si32(_mm_loadu_si128((const __m128i*)b.bytes.data())); }

// A loop that adds one to every byte, sixteen at a time, then one by one.
// rules: STN-273, SLV-262
// expect: silver: assuming std::span size <= 16
void add_one(std::span<std::uint8_t> s) {
  std::size_t i = 0;
  for (; i + 16 <= s.size(); i += 16) {
    __m128i v = _mm_loadu_si128((const __m128i*)(s.data() + i));
    _mm_storeu_si128((__m128i*)(s.data() + i), _mm_add_epi8(v, _mm_set1_epi8(1)));
  }
  for (; i < s.size(); ++i) s[i] = static_cast<std::uint8_t>(s[i] + 1);
}

// Elements that are const are no place to store.
// rules: STN-273
// expect: not-stone: the pointer argument of '_mm_storeu_si128' has a cast that drops const from the elements (STN-273)
void into_const(std::span<const std::uint8_t> c, __m128i v) { _mm_storeu_si128((__m128i*)c.data(), v); }

// A store is a statement of its own.
// rules: STN-273
// expect: not-stone: calls the intrinsic '_mm_storeu_si128', a store, inside an expression (a vector store is a statement of its own) (STN-273)
int store_in_expression(__m128i v) {
  std::array<std::int32_t, 4> a{};
  return (_mm_storeu_si128((__m128i*)a.data(), v), a[0]);
}

// A store writes the elements, as a[k] = v does: one buffer passed as two
// arguments is two views of it.
// rules: STN-273, SLV-262
// expect: silver: assuming type std::array
void copy_into(std::array<std::int32_t, 4>& to, const std::array<std::int32_t, 4>& from) {
  _mm_storeu_si128((__m128i*)to.data(), _mm_loadu_si128((const __m128i*)from.data()));
}

// rules: STN-273
// expect: not-stone: may be the same object and one is changed
void copy_onto_itself(std::array<std::int32_t, 4>& a) { copy_into(a, a); }

// A task that reads the elements races with the store.
// rules: STN-273, STN-206
// expect: not-stone: changes 'v[*]' while the task of 't' may read 'v'
void store_while_read(std::vector<std::uint8_t>& v, __m128i x) {
  PORK_PRE(v.size() >= 16);
  std::jthread t([&v] { (void)v[0]; });
  _mm_storeu_si128((__m128i*)v.data(), x);
}

union Bytes {
  std::uint8_t b[16];
  float f[4];
};

// A member of a union is no buffer: another member may be the one with a value.
// rules: STN-273
// expect: not-stone: the pointer argument of '_mm_storeu_si128' is not a position in a buffer named directly
void into_union(Bytes& u, __m128i v) { _mm_storeu_si128((__m128i*)u.b, v); }

// rules: STN-273
// expect: not-stone: calls the intrinsic '_mm_store_si128', which requires an aligned address, which is not known for a buffer's data (write '_mm_storeu_si128') (STN-273)
void aligned_store(std::array<std::int32_t, 4>& a, __m128i v) { _mm_store_si128((__m128i*)a.data(), v); }

// rules: STN-273
// expect: not-stone: the intrinsic '_mm_storeu_si32' writes 4 bytes, not a whole number of elements of double (STN-273)
void half_a_double(std::array<double, 2>& d, __m128i v) { _mm_storeu_si32(d.data(), v); }
