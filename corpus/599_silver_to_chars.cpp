// pork-args: --silver
//
// SLV-135: std::to_chars ([charconv.to.chars]) into a local
// std::array<char, N>, for an integer or a float or double in
// the shortest form. The characters are not modelled: on success ptr is
// b.data() + pos with pos in [1, min(N, L)], L the longest shortest form of
// the type; otherwise ec is value_too_large and ptr is b.data() + N.
// std::string(b.data(), ptr) is the pos characters written.

// std-trust: builtin
#include <array>
#include <charconv>
#include <string>
#include <system_error>

namespace tochars {

// The form of a game log: the shortest text of a float, or "nan".
// rules: SLV-135
// expect: silver: assuming std::allocator::allocator, std::array::data, std::array::size, std::basic_string::basic_string, std::to_chars, std::to_chars text unknown
std::string number(float value) {
  std::array<char, 32> buffer{};
  const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  return ec == std::errc{} ? std::string(buffer.data(), end) : std::string{"nan"};
}

// A double has at most 24 characters: into 32 the call succeeds, and
// success writes at least one character.
// rules: SLV-135
// expect: silver: assuming
char first_char(double d) {
  std::array<char, 32> b{};
  const auto r = std::to_chars(b.data(), b.data() + 32, d);
  const std::string s(b.data(), r.ptr);
  return s[0];
}

// An int has at most 11 characters ("-2147483648"): 12 always suffice, so
// value_too_large does not come.
// rules: SLV-135
// expect: silver: assuming
int digits_of(int x) {
  std::array<char, 12> b{};
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), x);
  // analyzer: core.DivideZero: the analyzer does not model std::to_chars; an int needs at most 11 characters, so ec is std::errc{}
  return 100 / (ec == std::errc{} ? 1 : 0) + static_cast<int>(std::string(b.data(), end).size());
}

// Four characters do not hold every long: value_too_large, and then ptr is
// the end of the buffer.
// rules: SLV-135
// expect: stone: not silver: division by zero
int too_small(long x) {
  std::array<char, 4> b{};
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), x);
  return ec == std::errc{} ? 1 : 100 / (static_cast<int>(std::string(b.data(), end).size()) - 4);
}

// A float has at most 15 characters, not 16.
// rules: SLV-135
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char past_the_text(float f) {
  std::array<char, 32> b{};
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), f);
  const std::string s(b.data(), end);
  return s[15];
}

// The characters written are unknown: a digit is not known to be one.
// rules: SLV-135
// expect: stone: not silver: division by zero
int as_digit(unsigned x) {
  std::array<char, 16> b{};
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), x);
  return 100 / (b[0] - '0' + 1);
}

// Not translated: a buffer that is a parameter or a long double.
// rules: SLV-135
// expect: stone: not silver: Silver does not handle std::to_chars other than
int into_parameter(std::array<char, 16>& b, int x) {
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), x);
  return ec == std::errc{} ? 1 : 0;
}
// rules: SLV-135
// expect: silver: assuming
int in_hex(int x) {
  std::array<char, 16> b{};
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), x, 16);
  return ec == std::errc{} ? 1 : 0;
}
// rules: SLV-135, SLV-2
// expect: stone: not silver: Silver does not handle long double values in the target's x87 80-bit format
int long_double(long double x) {
  std::array<char, 64> b{};
  const auto [end, ec] = std::to_chars(b.data(), b.data() + b.size(), x);
  return ec == std::errc{} ? 1 : 0;
}

}  // namespace tochars

// rules: SLV-135
// expect: silver: assuming
std::string hex32(unsigned x) {
  std::array<char, 32> b{};
  const auto r = std::to_chars(b.data(), b.data() + b.size(), x, 16);
  return std::string(b.data(), r.ptr);
}

// A signed 32-bit integer can require 33 characters in binary.
// rules: SLV-135
// expect: stone: not silver: division by zero
int binary_short(int x) {
  std::array<char, 32> b{};
  const auto r = std::to_chars(b.data(), b.data() + b.size(), x, 2);
  return 100 / (r.ec == std::errc{} ? 1 : 0);
}

// rules: SLV-135
// expect: stone: not silver: precondition of 'std::to_chars': base is between 2 and 36
bool write_base(unsigned x, int base) {
  std::array<char, 32> b{};
  const auto r = std::to_chars(b.data(), b.data() + b.size(), x, base);
  return r.ec == std::errc{};
}

// rules: SLV-135
// expect: silver: assuming
std::string general17(double x) {
  std::array<char, 64> b{};
  const auto r = std::to_chars(b.data(), b.data() + b.size(), x, std::chars_format::general, 17);
  return std::string(b.data(), r.ptr);
}
