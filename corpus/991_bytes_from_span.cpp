// pork-args: --silver
// std-trust: builtin
//
// STN-253: sizeof x bytes from a span of bytes into a whole local x.

#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

// rules: STN-253
// expect: silver: assuming std::memcpy, std::span size <= 16, type std::span
int read_int(std::span<const unsigned char> buf, std::size_t off) {
  assert(off <= buf.size() && buf.size() - off >= sizeof(int));
  int v;
  std::memcpy(&v, buf.data() + off, sizeof v);
  return v;
}

// rules: STN-253
// expect: silver: assuming iec559 double, std::memmove, std::span size <= 16, type std::span
double read_first(std::span<const std::byte> buf) {
  assert(buf.size() >= sizeof(double));
  double d;
  std::memmove(&d, buf.data(), sizeof(double));
  return d;
}

// rules: STN-253
// expect: silver: assuming std::memcpy, std::span size <= 16, std::vector size <= 16, std::vector::size, type std::allocator, type std::span, type std::vector
int from_vector(const std::vector<unsigned char>& v) {
  assert(v.size() >= 8);
  return read_int(v, 4);
}

// Silver proves the bytes are inside the span.
// rules: STN-253, SLV-3
// expect: stone: not silver (error): buffer read inside the span
int unchecked(std::span<const unsigned char> buf, std::size_t off) {
  int v;
  std::memcpy(&v, buf.data() + off, sizeof v);
  return v;
}

// rules: STN-253, SLV-11
// expect: stone: not silver (error): reinterpreted bits that are not a bool
bool as_bool(std::span<const unsigned char> buf) {
  assert(!buf.empty());
  bool b;
  std::memcpy(&b, buf.data(), sizeof b);
  return b;
}

// The loan model follows the span.
// rules: STN-253, STN-62
// expect: not-stone: loans: changes 'v' while 's' borrows 'v[*]'
int after_growth(std::vector<unsigned char>& v) {
  std::span<const unsigned char> s = v;
  v.push_back(1);
  int x;
  assert(s.size() >= sizeof x);
  std::memcpy(&x, s.data(), sizeof x);
  return x;
}

// Not a byte span: the form is not allowed.
// rules: STN-253, STN-17
// expect: not-stone: memcpy other than between whole objects
int from_ints(std::span<const int> buf) {
  assert(!buf.empty());
  int v;
  std::memcpy(&v, buf.data(), sizeof v);
  return v;
}
