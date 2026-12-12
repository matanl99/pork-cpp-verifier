// pork-args: --silver
//
// SLV-111: std::from_chars for an integer ([charconv.from.chars]) on the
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

// Only base 10 is translated (yet).
// rules: SLV-111
// expect: stone: not silver: cannot translate to C: std::from_chars other than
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
