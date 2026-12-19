// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// s.assign_range(rg) and s.append_range(rg) with a std::string_view or a
// std::string rg are s = rg and s += rg (SLV-35): assign_range replaces the
// text, append_range adds to it, and the result must fit in the model.
// std-trust: builtin

#include <cassert>
#include <pork/annotations.hpp>
#include <string>
#include <string_view>

// rules: SLV-35
// expect: silver: assuming
int assigned_view() {
  std::string s("ABCA");
  assert(s.size() == 4);
  s.assign_range(std::string_view("XY"));
  assert(s == "XY");
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int appended_view() {
  std::string s("ABCA");
  s.append_range(std::string_view("XY"));
  assert(s == "ABCAXY" && s.size() == 6);
  return 1;
}

// rules: SLV-35
// expect: stone: not silver (error): assertion
int appended_view_wrong() {
  std::string s("ABCA");
  s.append_range(std::string_view("XY"));
  assert(s == "XY");
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int appended_string(const std::string& t) {
  PORK_PRE(t.size() <= 6);
  std::string s("AB");
  s.append_range(t);
  assert(s.size() == 2 + t.size());
  return 1;
}

// More than the model holds is a model limit (raise --vector-growth).
// rules: SLV-35
// expect: stone: not silver (model limit): std::string may grow beyond 8 elements
int appended_too_much() {
  std::string s("ABCDEF");
  s.append_range(std::string_view("GHI"));
  return 1;
}
