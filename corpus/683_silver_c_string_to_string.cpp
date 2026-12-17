// pork-args: --silver --vector-bound 4 --vector-growth=0
//
// SLV-45: a `const char*` that std reads up to its terminator, as
// std::string(p), s == p, s != p, s += p and s + p ([string.cons],
// [string.cmp], [string.op.plus], [string.op.append]: [p, p +
// traits::length(p)) a valid range), is the C string p points at: p is not
// null and its characters up to the first '\0' are in its object. A read
// past the object is a finding (no '\0' in it). In the proof of a function,
// a `const char*` parameter so read points at a C string of its own, of at
// most N characters, or is null.
// std-trust: builtin

#include <cstddef>
#include <string>

// rules: SLV-45
// expect: stone: not silver: precondition of 'std::string': s != nullptr
std::size_t unchecked_length(const char* p) { return std::string(p).size(); }

// rules: SLV-45
// expect: silver: assuming
std::size_t checked_length(const char* p) {
  if (p == nullptr) return 0;
  return std::string(p).size();
}

// rules: SLV-45
// expect: silver: assuming
bool is_named(const std::string& name, const char* p) {
  if (p == nullptr) return false;
  return name == p;
}

// rules: SLV-45
// expect: silver: assuming
bool differs(const std::string& name, const char* p) { return p != nullptr && name != p; }

// rules: SLV-45
// expect: silver: assuming
std::size_t literal_length() { return checked_length("abc"); }

// rules: SLV-45
// expect: silver: assuming
std::size_t empty_char() {
  const char c = 0;
  return checked_length(&c);
}

// A single char is a C string only when it is '\0'.
// rules: SLV-45
// expect: stone: not silver: dereference failure: pointer outside object bounds
// expect[esbmc]: stone: not silver: dereference failure: Access to object out of bounds
std::size_t letter_char() {
  const char c = 'x';
  return checked_length(&c);
}

// The length is that of the caller's text: five characters divide by zero.
// rules: SLV-45
// expect: stone: not silver: division by zero
int long_enough(const char* p) {
  if (p == nullptr) return 0;
  std::string s(p);
  return 10 / static_cast<int>(s.size() - 5);
}

// rules: SLV-45
// expect: silver: assuming
std::size_t own_c_str(const std::string& s) { return std::string(s.c_str()).size(); }

// rules: SLV-45
// expect: stone: not silver: std::string may grow beyond
std::size_t appended(std::string s, const char* p) {
  if (p == nullptr) return 0;
  s += p;
  return s.size();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"unchecked_length", [] { return static_cast<int>(unchecked_length(nullptr)); }},
    {"checked_length", [] { return checked_length("abc") == 3 && checked_length(nullptr) == 0 ? 0 : 1; }},
    {"is_named", [] { return is_named("ab", "ab") && !is_named("ab", nullptr) ? 0 : 1; }},
    {"differs", [] { return differs("ab", "a") ? 0 : 1; }},
    {"literal_length", [] { return literal_length() == 3 ? 0 : 1; }},
    {"empty_char", [] { return static_cast<int>(empty_char()); }},
    {"letter_char", [] { return static_cast<int>(letter_char()); }},
    {"long_enough", [] { return long_enough("abcdefg") == 5 ? 0 : 1; }},
    {"own_c_str", [] { return own_c_str("ab") == 2 ? 0 : 1; }},
    {"appended", [] { return appended("ab", "cdef") == 6 ? 0 : 1; }})
#endif
