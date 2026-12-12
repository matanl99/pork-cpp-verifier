// pork-args: --silver
//
// SLV-84: a std::vector or std::string built from a range, assigned
// from a range, or extended with the whole of a std::array.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

using Bytes = std::vector<unsigned char>;

// rules: SLV-84
// expect: silver: assuming
std::size_t copy_all(const Bytes& in) {
  Bytes out(in.begin(), in.end());
  return out.size();
}

// rules: SLV-84
// expect: silver: assuming
std::size_t skip_header(const Bytes& in) {
  if (in.size() < 2) return 0;
  Bytes body(in.begin() + 2, in.end());
  return body.size();
}

// The first element of a copy of a possibly empty input.
// rules: SLV-84
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
unsigned char first_of_copy(const Bytes& in) {
  Bytes out(in.begin(), in.end());
  return out[0];
}

// rules: SLV-84
// expect: silver: assuming
std::size_t from_table(const std::array<unsigned char, 4>& table) {
  Bytes out(table.begin(), table.end());
  return out.size();
}

// rules: SLV-84
// expect: silver: assuming
std::size_t from_view(std::span<const unsigned char> view) {
  Bytes out(view.begin(), view.end());
  return out.size();
}

// rules: SLV-84
// expect: silver: assuming
std::size_t text_from_chars(const std::vector<char>& chars) {
  std::string text(chars.begin(), chars.end());
  return text.size();
}

// 30 elements do not fit the model's room (N + G = 24).
// rules: SLV-84
// expect: stone: not silver: std::vector may grow beyond 24 elements
std::size_t from_large_table(const std::array<unsigned char, 30>& table) {
  Bytes out(table.begin(), table.end());
  return out.size();
}

// rules: SLV-84
// expect: silver: assuming
std::size_t append_table(Bytes& out, const std::array<unsigned char, 3>& tail) {
  out.insert(out.end(), tail.begin(), tail.end());
  return out.size();
}

// rules: SLV-84
// expect: silver: assuming
std::size_t replace_with_table(Bytes& out, const std::array<unsigned char, 3>& table) {
  out.assign(table.begin(), table.end());
  return out.size();
}

// rules: SLV-84
// expect: silver: assuming
std::size_t replace_with(Bytes& out, const Bytes& in) {
  out.assign(in.begin(), in.end());
  return out.size();
}

// assign drops the old elements: the first may be gone.
// rules: SLV-84
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
unsigned char first_after_replace(Bytes& out, const Bytes& in) {
  out.assign(in.begin(), in.end());
  return out[0];
}

// rules: SLV-84
// expect: silver: assuming
std::size_t replace_text(std::string& out, const std::string& in) {
  out.assign(in.begin(), in.end());
  return out.size();
}

// Elements of another type: not translated yet.
// rules: SLV-84
// expect: stone: not silver: cannot translate to C: std::vector::vector from another element type
std::size_t widen(const std::vector<int>& in) {
  std::vector<long> out(in.begin(), in.end());
  return out.size();
}
