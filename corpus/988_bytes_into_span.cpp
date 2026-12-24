// pork-args: --silver
// std-trust: builtin
//
// STN-255: memcpy, memset and memmove into a std::span of bytes.

#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>
#include <thread>
#include <vector>

// rules: STN-255
// expect: silver: assuming std::memcpy, std::span size <= 16, type std::span
void store(std::span<unsigned char> out, std::size_t k, int x) {
  assert(k <= out.size() && out.size() - k >= sizeof x);
  std::memcpy(out.data() + k, &x, sizeof x);
}

// rules: STN-255, SLV-3
// expect: stone: not silver (error): bytes inside the buffer
void store_unchecked(std::span<unsigned char> out, std::size_t k, int x) {
  std::memcpy(out.data() + k, &x, sizeof x);
}

// rules: STN-255
// expect: silver: assuming std::memset, std::span size <= 16, type std::span
void clear(std::span<std::byte> out, std::size_t k, std::size_t n) {
  assert(k <= out.size() && out.size() - k >= n);
  std::memset(out.data() + k, 0, n);
}

// rules: STN-255
// expect: silver: assuming std::memmove, std::span size <= 16, type std::span
void shift_left(std::span<unsigned char> b, std::size_t n) {
  assert(n <= b.size());
  std::memmove(b.data(), b.data() + n, b.size() - n);
}

// memcpy shall not copy between overlapping bytes.
// rules: STN-255
// expect: silver: assuming std::memcpy, std::span size <= 16, type std::span
void copy_between(std::span<unsigned char> to, std::span<const unsigned char> from, std::size_t n) {
  assert(n <= to.size() && n <= from.size());
  std::memcpy(to.data(), from.data(), n);
}

// rules: STN-255
// expect: silver: assuming std::memcpy, std::span size <= 16, std::vector size <= 16, std::vector::size, type std::allocator, type std::span, type std::vector
void two_vectors(std::vector<unsigned char>& a, const std::vector<unsigned char>& b) {
  assert(a.size() >= 3 && b.size() >= 3);
  copy_between(a, b, 3);
}

// Two views of one vector: the call writes through one of them.
// rules: STN-255
// expect: not-stone: may be the same object and one is changed
void one_vector(std::vector<unsigned char>& v) {
  assert(v.size() >= 4);
  copy_between(std::span<unsigned char>(v).subspan(0, 3), std::span<const unsigned char>(v).subspan(1, 3), 3);
}

// A pointer is no bytes to store.
// rules: STN-255, STN-17
// expect: not-stone: memcpy other than between whole objects
void store_pointer(std::span<unsigned char> out, int* p) {
  std::memcpy(out.data(), &p, sizeof p);
}

// Not a buffer of bytes.
// rules: STN-255, STN-17
// expect: not-stone: memset over something other than a whole local or reference parameter
void clear_ints(std::span<int> out) {
  std::memset(out.data(), 0, sizeof(int));
}

// The write changes the elements, as out[0] = 0 does: a task that reads
// them races with it (STN-192, STN-206), here and through a call.
// rules: STN-255, STN-206
// expect: not-stone: changes 'v[*]' while the task of 't' may read 'v'
void clear_while_read(std::vector<unsigned char>& v) {
  std::span<unsigned char> s(v);
  std::jthread t([&v] { (void)v[0]; });
  std::memset(s.data(), 0, 1);
}

// rules: STN-255, STN-206
// expect: not-stone: changes 'v[*]' while the task of 't' may read 'v'
void shift_while_read(std::vector<unsigned char>& v) {
  std::jthread t([&v] { (void)v[0]; });
  shift_left(v, 0);
}

// rules: STN-255
// expect: not-stone: may be the same object and one is changed
void same_vector(std::vector<unsigned char>& v) {
  copy_between(v, v, 1);
}

// Within one span, memcpy shall not overlap: Silver.
// rules: STN-255
// expect: stone: not silver (error): memcpy between overlapping bytes (memmove allows it)
void overlap_in_one(std::span<unsigned char> b) {
  assert(b.size() >= 4);
  std::memcpy(b.data(), b.data() + 1, 3);
}
