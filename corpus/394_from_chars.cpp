// std::from_chars och std::to_chars (STN-39). Slutpekaren
// `x.data() + x.size()` (samma namngivna x av string, string_view, vector,
// array eller span) och fältet ptr i resultatet får bara vara början eller
// slutet av ett intervall (std.txt), en operand till == eller != eller till
// - med en pekare in i samma objekt. Resultatet är ett lånevärde: ptr lånar
// intervallets objekt (resultIn(0) i std.txt).

// std-trust: builtin

#include <algorithm>
#include <array>
#include <charconv>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// --- Godkända ---

// rules: STN-39, STN-84
// expect: stone: assuming std::from_chars, type std::basic_string_view, type std::char_traits
int parse_whole(const std::string_view text) {
  int value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size() || value <= 0) {
    return -1;
  }
  return value;
}

// rules: STN-39
// expect: stone: assuming std::from_chars, type std::basic_string_view, type std::char_traits
int parse_ec_only(const std::string_view text) {
  int value = 0;
  const std::errc ec = std::from_chars(text.data(), text.data() + text.size(), value).ec;
  return ec == std::errc{} ? value : -1;
}

// r.ptr är början på nästa intervall.
// rules: STN-39
// expect: stone: assuming std::basic_string::data, std::basic_string::size, std::from_chars, type std::allocator, type std::basic_string, type std::char_traits
int parse_two(const std::string& text) {
  int a = 0;
  int b = 0;
  const std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), a);
  if (r.ec != std::errc{}) {
    return -1;
  }
  const std::from_chars_result s = std::from_chars(r.ptr, text.data() + text.size(), b);
  return s.ec == std::errc{} ? a + b : -1;
}

// to_chars skriver intervallet; std::string(first, last) läser det.
// rules: STN-39, STN-123
// expect: stone: assuming std::allocator::allocator, std::array::data, std::array::size, std::basic_string::basic_string, std::to_chars, type std::allocator, type std::array, type std::basic_string, type std::char_traits
std::string to_text(const int n) {
  std::array<char, 16> buf{};
  const std::to_chars_result r = std::to_chars(buf.data(), buf.data() + buf.size(), n);
  if (r.ec != std::errc{}) {
    return std::string();
  }
  return std::string(buf.data(), r.ptr);
}

// rules: STN-39, STN-123, STN-136
// expect: stone: assuming std::allocator::allocator, std::array::data, std::array::size, std::basic_string::append
std::string append_hex(unsigned v) {
  std::array<char, 16> hex{};
  const std::to_chars_result r = std::to_chars(hex.data(), hex.data() + hex.size(), v, 16);
  std::string text = "x";
  text.append(hex.data(), r.ptr);
  return text;
}

// rules: STN-39, STN-123, STN-136
// expect: stone: assuming std::allocator::allocator, std::array::data, std::array::size, std::basic_string::append
std::string append_hex_count(unsigned v) {
  std::array<char, 16> hex{};
  const std::to_chars_result r = std::to_chars(hex.data(), hex.data() + hex.size(), v, 16);
  std::string text = "x";
  text.append(hex.data(), static_cast<std::size_t>(r.ptr - hex.data()));
  return text;
}

// Antalet lästa tecken: två pekare in i samma objekt (STN-136).
// rules: STN-39, STN-136
// expect: stone: assuming std::from_chars, type std::basic_string_view, type std::char_traits
int consumed(const std::string_view text) {
  int value = 0;
  const std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), value);
  return static_cast<int>(r.ptr - text.data());
}

// Slutpekaren i en std-algoritm, som begin()/end().
// rules: STN-39, STN-77
// expect: stone: assuming std::count, type std::basic_string_view, type std::char_traits
long count_a(const std::string_view text) { return std::count(text.data(), text.data() + text.size(), 'a'); }

// rules: STN-39, STN-77
// expect: stone: assuming std::fill, std::vector::data, std::vector::size, type std::allocator, type std::vector
void fill_ones(std::vector<int>& v) { std::fill(v.data(), v.data() + v.size(), 1); }

// --- Underkända ---

// Avreferering: r.ptr kan vara slutet.
// rules: STN-39
// expect: not-stone: the pointer 'r.ptr' of a from_chars or to_chars result may be one past the end
bool next_is_comma(const std::string_view text) {
  int value = 0;
  const std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), value);
  return *r.ptr == ',';
}

// rules: STN-39, STN-84
// expect: not-stone: the pointer 'e' of a from_chars or to_chars result may be one past the end
char deref_binding(const std::string_view t) {
  int v = 0;
  const auto [e, ec] = std::from_chars(t.data(), t.data() + t.size(), v);
  return *e;
}

// A copy in a local is the same position: it may not be dereferenced.
// rules: STN-39
// expect: not-stone: 'p' (the pointer 'r.ptr' of a from_chars or to_chars result) may be one past the end
char copy_ptr(const std::string_view t) {
  int v = 0;
  const std::from_chars_result r = std::from_chars(t.data(), t.data() + t.size(), v);
  const char* p = r.ptr;
  return *p;
}

// rules: STN-89
// expect: stone: requires non-null 'p'
char peek(const char* p) { return *p; }

// rules: STN-39
// expect: not-stone: the pointer 'r.ptr' of a from_chars or to_chars result may be one past the end
char to_user(const std::string_view t) {
  int v = 0;
  const auto r = std::from_chars(t.data(), t.data() + t.size(), v);
  return peek(r.ptr);
}

// rules: STN-39
// expect: not-stone: 'e' (the end pointer 't.data() + t.size()') may be one past the end
char saved_end(const std::string_view t) {
  const char* e = t.data() + t.size();
  return *e;
}

// fill_n har inget intervall: slutet vore en position att skriva i.
// rules: STN-39
// expect: not-stone: calls std::fill_n so that it may reach 1 position from 'a.data() + a.size()'
void fill_past(std::array<char, 4>& a) { std::fill_n(a.data() + a.size(), 1, 'x'); }

// rules: STN-39
// expect: not-stone: loans: compares 'text[*]' with 'other[*]', which are not known to be the same object
bool wrong_end(const std::string_view text, const std::string_view other) {
  int value = 0;
  const std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), value);
  return r.ptr == other.data() + other.size();
}

// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: +
int mixed_end(const std::string_view a, const std::string_view b) {
  int value = 0;
  std::from_chars(a.data(), a.data() + b.size(), value);
  return value;
}

// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: +
long other_length(const std::string_view t) { return std::count(t.data(), t.data() + t.length(), 'a'); }

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::from_chars' is 'a[*]' to 'b[*]'
int two_objects(const std::string& a, const std::string& b) {
  int v = 0;
  std::from_chars(a.data(), b.data() + b.size(), v);
  return v;
}

// rules: STN-62
// expect: not-stone: loans: changes 's' while 'r' borrows 's[*]' and is used later
bool changed_while_borrowed(std::string s) {
  int value = 0;
  const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), value);
  s += "x";
  return r.ptr == s.data() + s.size();
}

// rules: STN-62
// expect: not-stone: loans: operands 's[*]' and 's[*]' of the call to 'std::from_chars' may be the same object
char self_alias(std::string s) {
  std::from_chars(s.data(), s.data() + s.size(), s[0]);
  return s[0];
}

// rules: STN-136
// expect: not-stone: loans: subtracts 'b[*]' from 'a[*]', which are not known to be the same object
long diff_other(const std::string_view a, const std::string_view b) {
  int v = 0;
  const auto r = std::from_chars(a.data(), a.data() + a.size(), v);
  return r.ptr - b.data();
}

// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: +
int skip_first(const std::string_view text) {
  int value = 0;
  std::from_chars(text.data() + 1, text.data() + text.size(), value);
  return value;
}

// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: <
bool before_end(const std::string_view text) {
  int value = 0;
  const std::from_chars_result r = std::from_chars(text.data(), text.data() + text.size(), value);
  return r.ptr < text.data() + text.size();
}

// Vid fel skrivs inget: målet ska vara tilldelat (STN-17).
// rules: STN-17
// expect: not-stone: local variable 'value' without initializer
int uninitialized(const std::string_view text) {
  int value;
  std::from_chars(text.data(), text.data() + text.size(), value);
  return value;
}

// A local pointer that holds the end pointer is the same end, when every
// use reads it where the end is allowed; the loan of s goes with it.
// rules: STN-39
// expect: stone: assuming
int named_end(std::string_view s) {
  int v = 0;
  const char* end = s.data() + s.size();
  const auto result = std::from_chars(s.data(), end, v);
  if (result.ptr != end || result.ec != std::errc{}) return -1;
  return v;
}

// rules: STN-39
// expect: stone: assuming
long named_length(std::string_view s) {
  const char* end = s.data() + s.size();
  return end - s.data();
}

// rules: STN-39, STN-62
// expect: not-stone: loans: changes 's' while 'end' borrows 's[*]'
int named_end_changed(std::string& s) {
  int v = 0;
  const std::string& c = s;
  const char* end = c.data() + c.size();
  s += "1";
  const auto result = std::from_chars(c.data(), end, v);
  return result.ec == std::errc{} ? v : -1;
}

// rules: STN-39
// expect: not-stone: 'end' holds the end pointer 's.data() + s.size()': it may only be read
int named_end_reassigned(std::string_view s, std::string_view t) {
  int v = 0;
  const char* end = s.data() + s.size();
  end = t.data();
  const auto result = std::from_chars(s.data(), end, v);
  return result.ec == std::errc{} ? v : -1;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"parse_whole", [] { return parse_whole("42") == 42 && parse_whole("4x") == -1 && parse_whole({}) == -1 ? 0 : 1; }},
    {"parse_ec_only", [] { return parse_ec_only("7") == 7 && parse_ec_only(std::string_view{}) == -1 ? 0 : 1; }},
    {"parse_two", [] { return parse_two("3-1") == 2 && parse_two("12") == -1 && parse_two("") == -1 ? 0 : 1; }},
    {"append_hex", [] { return append_hex(42) == "x2a" ? 0 : 1; }},
    {"append_hex_count", [] { return append_hex_count(42) == "x2a" ? 0 : 1; }},
    {"to_text", [] { return to_text(-123) == "-123" ? 0 : 1; }},
    {"consumed", [] { return consumed("12x") == 2 && consumed({}) == 0 ? 0 : 1; }},
    {"count_a", [] { return count_a("banana") == 3 && count_a({}) == 0 ? 0 : 1; }},
    {"fill_ones", [] { std::vector<int> v(3), e; fill_ones(v); fill_ones(e); return v[2] == 1 ? 0 : 1; }},
    {"next_is_comma", [] { std::vector<char> v{'1', '2'}; return next_is_comma({v.data(), v.size()}) ? 1 : 0; }},
    {"deref_binding", [] { std::vector<char> v{'1'}; return deref_binding({v.data(), v.size()}) == 0 ? 0 : 0; }},
    {"saved_end", [] { std::vector<char> v{'1'}; return saved_end({v.data(), v.size()}) == 0 ? 0 : 0; }},
    {"fill_past", [] { std::array<char, 4> a{}; fill_past(a); return 0; }},
    {"named_end", [] { return named_end("42") == 42 && named_end("4x") == -1 ? 0 : 1; }},
    {"named_length", [] { return named_length("abc") == 3 ? 0 : 1; }})
#endif
