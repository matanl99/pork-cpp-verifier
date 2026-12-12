// pork-args: --silver
//
// SLV-95: std::copy(a.begin(), a.end(), d_first) with a the whole of a
// std::array: its N elements are copied from d_first, which
// must have room for them. Found writing 8 bytes into a std::vector at an
// index without pointers: both compilers make it one 8-byte store.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <string>
#include <vector>

// rules: SLV-95
// expect: silver: assuming
void store8(std::vector<std::uint8_t>& out, std::size_t at, std::uint64_t acc) {
  PORK_PRE(at <= out.size() && out.size() - at >= 8);
  std::array<std::uint8_t, 8> b{};
  for (std::size_t i = 0; i < 8; ++i) b[i] = static_cast<std::uint8_t>(acc >> (56U - 8U * i));
  std::copy(b.begin(), b.end(), out.begin() + static_cast<std::ptrdiff_t>(at));
}

// The destination is too short when at is near the end.
// rules: SLV-95
// expect: stone: not silver: precondition of 'std::copy': the destination holds [first, last)
void store8_no_room(std::vector<std::uint8_t>& out, std::size_t at) {
  PORK_PRE(at <= out.size());
  const std::array<std::uint8_t, 8> b{};
  std::copy(b.begin(), b.end(), out.begin() + static_cast<std::ptrdiff_t>(at));
}

// The copied values are the array's, in order.
// rules: SLV-95
// expect: silver: assuming
std::uint8_t last_copied(std::vector<std::uint8_t>& out) {
  PORK_PRE(out.size() == 4);
  PORK_POST(std::uint8_t r, r == 6);
  const std::array<std::uint8_t, 4> b{9, 8, 7, 6};
  std::copy(b.cbegin(), b.cend(), out.begin());
  return out[3];
}

// rules: SLV-95
// expect: stone: not silver: postcondition of 'wrong_value'
std::uint8_t wrong_value(std::vector<std::uint8_t>& out) {
  PORK_PRE(out.size() == 4);
  PORK_POST(std::uint8_t r, r == 7);
  const std::array<std::uint8_t, 4> b{9, 8, 7, 6};
  std::copy(b.begin(), b.end(), out.begin());
  return out[3];
}

// rules: SLV-95
// expect: silver: assuming
void into_string(std::string& s) {
  PORK_PRE(s.size() >= 2);
  const std::array<char, 2> b{'h', 'i'};
  std::copy(b.begin(), b.end(), s.begin());
}

// Another element type would convert each element: not translated.
// rules: SLV-95
// expect: stone: not silver: cannot translate to C: std::copy into another element type
void other_type(std::vector<int>& out) {
  PORK_PRE(out.size() >= 2);
  const std::array<short, 2> b{1, 2};
  std::copy(b.begin(), b.end(), out.begin());
}
