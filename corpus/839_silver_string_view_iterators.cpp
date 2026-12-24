// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// begin() and end() of a std::string_view, and the reverse iterators of a
// std::string or std::string_view, written in place on a variable, are
// positions in it (SLV-48): *v.begin() needs a non-empty view, *s.rbegin()
// is the last character and needs it != rend(), and == and != compare
// positions in the same string.
// std-trust: builtin

#include <cassert>
#include <string>
#include <string_view>

// rules: SLV-48
// expect: silver: assuming
int view_ends() {
  std::string_view v("ABCA");
  assert(*v.begin() == 'A' && *v.cbegin() == 'A');
  assert(v.end() != v.begin() && !(v.cend() == v.cbegin()));
  assert(*v.rbegin() == 'A' && v.rend() != v.crbegin());
  return 1;
}

// rules: SLV-48
// expect: silver: assuming
int reverse_direction() {
  const std::string s("ABC");
  assert(*s.rbegin() == 'C' && *s.crbegin() == 'C');
  assert(s.rbegin() != s.rend() && *s.rbegin() != *s.begin());
  std::string_view v("XYZ");
  assert(*v.rbegin() == 'Z');
  return 1;
}

// An empty range: begin() == end(), rbegin() == rend().
// rules: SLV-48
// expect: silver: assuming
int empty_range() {
  std::string_view v("");
  const std::string s;
  assert(v.begin() == v.end() && v.rbegin() == v.rend());
  assert(s.rbegin() == s.crend());
  return 1;
}

// begin() of a view that may be empty may be null: Stone rejects the read.
// rules: SLV-48, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int view_deref_empty(std::string_view v) {
  return *v.begin() == 'A' ? 1 : 0;
}

// rules: SLV-48
// expect: stone: not silver (error): precondition of 'std::string::reverse_iterator::operator*': it != rend()
int string_rderef_empty(const std::string& s) {
  return *s.rbegin() == 'A' ? 1 : 0;
}

// rules: SLV-48
// expect: silver: assuming
int view_deref_checked(std::string_view v) {
  if (v.begin() == v.end()) return 0;
  return *v.begin() == *v.crbegin() ? 1 : 2;
}

// rend() is past the first character: no element.
// rules: SLV-48
// expect: stone: not silver (error): precondition of 'std::string_view::reverse_iterator::operator*': it != rend()
int view_rend_deref(std::string_view v) {
  return *v.crend() == 'A' ? 1 : 0;
}
