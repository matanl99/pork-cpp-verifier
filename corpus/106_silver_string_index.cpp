// pork-args: --silver
//
// A direct read of s[s.size()] yields '\0', also on a mutable string
// ([string.access], SLV-35). Writes keep the strict bound.

#include <cassert>
#include <string>

// rules: SLV-35
// expect: silver: assuming
int ok_terminator(const std::string& s) { return 100 / (s[s.size()] + 1); }

// rules: SLV-35
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char bad_past_end(const std::string& s) { return s[s.size() + 1]; }

// rules: SLV-35
// expect: stone: not silver: precondition of 'std::string::operator[]': index < size()
void bad_write_at_size(std::string& s) { s[s.size()] = 'x'; }

// rules: SLV-35
// expect: silver: assuming
char read_mutable(std::string& s) {
  char c = (s[s.size()]);
  assert(c == 0);
  return c;
}

// rules: SLV-35
// expect: silver: assuming
char read_empty() {
  std::string s;
  char c = s[0];
  assert(c == 0);
  return c;
}

// rules: SLV-35
// expect: stone: not silver: assertion 'c != 0'
char wrong_terminator() {
  std::string s = "abc";
  char c = s[3];
  assert(c != 0);
  return c;
}

// rules: SLV-35
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char past_mutable(std::string& s) { return s[s.size() + 1]; }

// rules: SLV-35
// expect: stone: not silver: precondition of 'std::string::operator[]': index < size()
void write_alias(std::string& s) {
  char& c = s[s.size()];
  c = 'x';
}

// rules: SLV-35, SLV-43
// expect: stone: not silver: precondition of 'std::string::at': index < size()
char at_end(std::string& s) { return s.at(s.size()); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"ok_terminator", [] { return ok_terminator("ab") == 100 ? 0 : 1; }},
    {"read_mutable", []() -> int { std::string s = "ab"; return read_mutable(s); }},
    {"read_empty", []() -> int { return read_empty(); }},
    // Not silver och larmar (_GLIBCXX_ASSERTIONS): caught, inte HOLE.
    {"bad_past_end", [] { return bad_past_end("ab") == 0 ? 0 : 1; }},
    {"bad_write_at_size", [] { std::string s = "ab"; bad_write_at_size(s); return 0; }})
#endif
