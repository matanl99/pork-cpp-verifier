// pork-args: --silver
//
// SLV-111: std::from_chars for an integer or a floating-point value
// ([charconv.from.chars]) on the
// whole of a string or view, `std::from_chars(s.data(), s.data() +
// s.size(), value)`. The digits are not modelled: the result is any one that
// the standard allows. The cases below only prove if each part of that is
// kept: an error exactly when nothing matched, the value unchanged after an
// error, and ptr compared with s.data() + k as an index.

// std-trust: builtin
#include <charconv>
#include <string>
#include <string_view>
#include <system_error>

// The form of the payroll parser: whole text, positive value.
// rules: SLV-111
// expect: silver: assuming
int whole_positive(std::string_view text) {
  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size() || value <= 0) return -1;
  return 1000 / value;
}

// "0" parses: the value may be 0.
// rules: SLV-111
// expect: stone: not silver: division by zero
int divide_by_value(const std::string& text) {
  int value = 1;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{}) return 0;
  return 1000 / value;
}

// After an error the value is the one before the call.
// rules: SLV-111
// expect: silver: assuming
int unchanged_on_error(std::string_view text) {
  int value = 7;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{}) return 100 / (value - 6);
  return 0;
}

// Success, and also overflow, consumed at least one character.
// rules: SLV-111
// expect: silver: assuming
char matched_something(std::string_view text) {
  long value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error == std::errc{} || error == std::errc::result_out_of_range) return text[0];
  return 0;
}

// Nothing matched exactly when the error is invalid_argument.
// rules: SLV-111
// expect: silver: assuming
char invalid_at_start(std::string_view text) {
  unsigned value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  return end == text.data() && error != std::errc::invalid_argument ? text[text.size()] : 0;
}

// An empty text may also parse to nothing: text[0] is not safe after an error.
// rules: SLV-111
// expect: stone: not silver: precondition of 'std::string_view::operator[]': index < size()
char first_after_error(std::string_view text) {
  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  return error == std::errc{} ? 0 : text[0];
}

// The result in a named const variable.
// rules: SLV-111
// expect: silver: assuming
int named_result(const std::string& text) {
  int value = 0;
  const std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), value);
  if (r.ec != std::errc{} || r.ptr != text.data() + text.size()) return 0;
  return value;
}

// Explicit integer bases use the same unknown-value model.
// rules: SLV-111
// expect: silver: assuming
int other_base(std::string_view text) {
  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
  return error == std::errc{} ? value : 0;
}

// The text changes in the function: data() would not be the same.
// rules: SLV-111
// expect: stone: not silver: cannot translate to C: std::from_chars other than
int changed_text(std::string_view text) {
  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  text.remove_prefix(text.size());
  return end == text.data() ? value : 0;
}

// A result that is not const may be assigned again: ptr is not followed.
// rules: SLV-111
// expect: stone: not silver: cannot translate to C: std::from_chars_result::ptr compared with
int mutable_result(const std::string& text) {
  int value = 0;
  std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), value);
  return r.ptr == text.data() ? 0 : value;
}

// A float: the same model, and the value may be any float, an infinity or
// a NaN included ("inf", "nan").
// rules: SLV-111
// expect: silver: assuming
int float_unchanged_on_error(std::string_view word) {
  float value = 7.0f;
  const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), value);
  // analyzer: core.DivideZero: the analyzer does not model std::from_chars, which leaves value unchanged on an error ([charconv.from.chars])
  if (ec != std::errc{}) return value == 7.0f ? 1 : 100 / 0;
  return end == word.data() + word.size() ? 2 : 3;
}
// rules: SLV-111
// expect: stone: not silver: float-to-integer conversion out of range
int float_to_int(std::string_view word) {
  double value = 0;
  const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), value);
  if (ec != std::errc{}) return 0;
  return static_cast<int>(value);
}
// Explicit floating formats use the same unknown-value model.
// rules: SLV-111
// expect: silver: assuming
int fixed_format(std::string_view word) {
  double value = 0;
  const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), value, std::chars_format::fixed);
  return ec == std::errc{} ? 1 : 0;
}

// rules: SLV-111
// expect: silver: assuming
int read_base(std::string_view text, int base) {
  if (base < 2 || base > 36) return -1;
  int value = 0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value, base);
  return r.ptr == text.data() ? -1 : value;
}

// rules: SLV-111
// expect: stone: not silver: precondition of 'std::from_chars': base is between 2 and 36
int unchecked_base(std::string_view text, int base) {
  int value = 0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value, base);
  return r.ec == std::errc{} ? value : 0;
}

// rules: SLV-111
// expect: silver: assuming
bool read_suffix(std::string_view text, bool hex) {
  if (text.empty()) return false;
  const std::string_view rest = text.substr(1);
  double value = 0;
  const auto format = hex ? std::chars_format::hex : std::chars_format::general;
  const auto r = std::from_chars(rest.data(), rest.data() + rest.size(), value, format);
  return r.ec == std::errc{};
}
