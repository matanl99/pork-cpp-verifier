// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// s.assign(x) with one argument is s = x (SLV-35): a literal, a C string or
// another std::string replaces the text and the length.
// std-trust: builtin

#include <cassert>
#include <string>

// rules: SLV-35
// expect: silver: assuming
int assigned_literal() {
  std::string s("ABCA");
  assert(s.size() == 4);
  s.assign("XY");
  assert(s == "XY" && s.size() == 2);
  return 1;
}

// rules: SLV-35
// expect: stone: not silver (error): assertion
int assigned_literal_wrong() {
  std::string s("ABCA");
  assert(s.size() == 4);
  s.assign("XY");
  assert(s.size() == 4);
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int assigned_string(const std::string& t) {
  std::string s("ABCA");
  assert(s.size() == 4);
  s.assign(t);
  assert(s == t);
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int assigned_empty() {
  std::string s("ABCA");
  assert(s.size() == 4);
  s.assign("");
  assert(s.empty());
  return 1;
}
