// pork-args: --silver
// std-trust: builtin
//
// A read or a write of a known local string stream as the single branch of
// an if or an else, with or without braces, or after a case label, is a
// statement of SLV-176 as one in a block.

#include <cassert>
#include <sstream>
#include <string>

// rules: SLV-176
// expect: silver: assuming
void read_in_bare_then(bool read) {
  std::istringstream s("42");
  int n = 0;
  if (read) s >> n;
  assert(n == (read ? 42 : 0));
}

// rules: SLV-176
// expect: stone: not silver (error): assertion
void read_in_bare_then_wrong(bool read) {
  std::istringstream s("42");
  int n = 0;
  if (read) s >> n;
  assert(n == 42);
}

// rules: SLV-176
// expect: silver: assuming
int read_in_bare_else(bool skip) {
  std::istringstream s("7 8");
  int m = 0;
  int n = 0;
  if (skip) n = 1; else s >> m >> n;
  assert(m + n == (skip ? 1 : 15));
  return m + n;
}

// rules: SLV-176
// expect: silver: assuming
void line_in_bare_then(bool read) {
  std::istringstream s("ab\ncd");
  std::string t;
  if (read) std::getline(s, t);
  std::getline(s, t);
  assert(t == (read ? "cd" : "ab"));
}

// rules: SLV-176
// expect: silver: assuming
void write_in_bare_branches(bool first) {
  std::ostringstream s;
  if (first) s << 12; else s << 'x';
  assert(s.str().size() == (first ? 2u : 1u));
}

// rules: SLV-176
// expect: stone: not silver (error): assertion
void write_in_bare_branches_wrong(bool first) {
  std::ostringstream s;
  if (first) s << 12; else s << 'x';
  assert(s.str().size() == 2u);
}

// rules: SLV-176
// expect: silver: assuming
int read_after_case(int k) {
  std::istringstream s("5 6");
  int m = 0;
  int n = 0;
  switch (k) {
    case 0:
      s >> n;
      break;
    default:
      s >> m >> n;
      break;
  }
  assert(m + n == (k == 0 ? 5 : 11));
  return n;
}
