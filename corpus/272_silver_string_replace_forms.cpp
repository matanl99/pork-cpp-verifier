// SLV-82: de återstående formerna av std::string::replace
// ([string.replace]): ersättningen ("literal", n), en string_view, en
// klammerlista och ett iteratorpar (j1, j2), efter (i1, i2) eller (pos, count).
// Ersättningen beräknas före bytet; Stone har visat att den inte refererar in
// i strängen (STN-150).
// pork-args: --silver --vector-growth=0
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
#include <cassert>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include <pork/annotations.hpp>

// --- godtas ------------------------------------------------------------------

// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_literal_n() {
  std::string s = "abcd";
  s.replace(s.begin() + 1, s.begin() + 3, "XYZ", 2);
  assert(s == "aXYd");
}

// n = längden + 1 tar med literalens NUL.
// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_literal_nul() {
  std::string s = "ab";
  s.replace(s.begin(), s.end(), "xy", 3);
  assert(s.size() == 3 && s[0] == 'x' && s[2] == '\0');
}

// NUL inuti literalen räknas med n.
// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_literal_inner_nul() {
  std::string s = "ab";
  s.replace(s.begin(), s.begin() + 1, "x\0y", 3);
  assert(s.size() == 4 && s[1] == '\0' && s[2] == 'y' && s[3] == 'b');
}

// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_list() {
  std::string s = "abc";
  s.replace(s.begin(), s.begin() + 1, {'x', 'y'});
  assert(s == "xybc");
}

// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_view(std::string_view v) {
  PORK_PRE(v.size() <= 8);
  std::string s = "ab";
  s.replace(s.begin(), s.end(), v);
  assert(s == v);
}

// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_iters(const std::string& t) {
  PORK_PRE(t.size() >= 1 && t.size() <= 8);
  std::string s = "ab";
  s.replace(s.begin() + 1, s.end(), t.begin() + 1, t.end());
  assert(s.size() == t.size() && s[0] == 'a');
}

// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void iter_vector(const std::vector<char>& t) {
  PORK_PRE(t.size() <= 8);
  std::string s = "ab";
  s.replace(s.begin(), s.end(), t.begin(), t.end());
  assert(s.size() == t.size());
}

// rules: SLV-47, SLV-82
// expect: silver: assuming
void pos_literal_n() {
  std::string s = "abcd";
  s.replace(1, 2, "XYZ", 1);
  assert(s == "aXd");
}

// rules: SLV-47, SLV-82
// expect: silver: assuming
void pos_view(std::string_view v) {
  PORK_PRE(v.size() <= 8);
  std::string s = "abcd";
  s.replace(1, 2, v);
  assert(s.size() == v.size() + 2 && s[0] == 'a' && s[s.size() - 1] == 'd');
}

// --- fynd i Silver -----------------------------------------------------------

// rules: STN-150, SLV-82
// expect: stone: not silver: precondition of 'std::string::replace': [s, s + n) is a valid range
unsigned literal_too_short() {
  std::string s = "ab";
  s.replace(s.begin(), s.end(), "xy", 4);
  return static_cast<unsigned>(s.size());
}

// rules: STN-150, SLV-82
// expect: stone: not silver: precondition of 'std::string::replace': [j1, j2) is a valid range
unsigned iters_reversed(const std::string& t) {
  PORK_PRE(t.size() >= 2);
  std::string s = "ab";
  s.replace(s.begin(), s.end(), t.begin() + 1, t.begin());
  return static_cast<unsigned>(s.size());
}

// rules: STN-150, SLV-82
// expect: stone: not silver: std::string may grow beyond 16 elements (raise --vector-growth)
unsigned view_too_long(std::string_view v) {
  std::string s = "ab";
  s.replace(s.begin(), s.begin() + 1, v);
  return static_cast<unsigned>(s.size());
}

// rules: SLV-47, SLV-82
// expect: stone: not silver: std::string::replace throws std::out_of_range: pos > size()
unsigned pos_past_end() {
  std::string s = "ab";
  s.replace(3, 1, "xyz", 2);
  return static_cast<unsigned>(s.size());
}

// rules: SLV-82
// expect: stone: not silver: assertion 's == "aXYd"'
void wrong_count() {
  std::string s = "abcd";
  s.replace(1, 2, "XYZ", 3);
  assert(s == "aXYd");
}

// The replacement from str.c_str() or str.data() of another string: (p)
// takes the characters up to the first '\0', (p, n) the first n of
// str[0], ..., str[size()], where str[size()] is '\0'.
// rules: STN-150, SLV-82
// expect: silver: assuming
void c_str_whole() {
  std::string t = "xy";
  t.push_back('\0');
  t.push_back('z');
  std::string s = "abc";
  s.replace(1, 1, t.c_str());
  assert(s == "axyc");
}

// rules: STN-150, SLV-80, SLV-82
// expect: silver: assuming
void c_str_count() {
  const std::string t = "xyz";
  std::string s = "abcd";
  s.replace(s.begin() + 1, s.begin() + 3, t.c_str(), 2);
  assert(s == "axyd");
}

// rules: STN-150, SLV-82
// expect: silver: assuming
void data_with_nul() {
  const std::string t = "xy";
  std::string s = "a";
  s.replace(0, 1, t.data(), t.size() + 1);
  assert(s.size() == 3 && s[0] == 'x' && s[2] == '\0');
}

// rules: STN-150, SLV-82
// expect: silver: assuming
unsigned c_str_param(const std::string& t, std::size_t n) {
  PORK_PRE(n <= t.size());
  std::string s = "a";
  s.replace(0, 1, t.c_str(), n);
  return static_cast<unsigned>(s.size());
}

// rules: STN-150, SLV-82
// expect: stone: not silver: precondition of 'std::string::replace': [s, s + n) is a valid range
unsigned c_str_past_end() {
  const std::string t = "xy";
  std::string s = "ab";
  s.replace(0, 1, t.c_str(), 4);
  return static_cast<unsigned>(s.size());
}

// rules: STN-150, SLV-82
// expect: stone: not silver: assertion 's == "axyc"'
void c_str_wrong() {
  std::string t = "xy";
  t.push_back('\0');
  std::string s = "abc";
  s.replace(1, 1, t.c_str());
  s.push_back('\0');
  assert(s == "axyc");
}

// A pointer into the string itself is rejected by Stone (STN-150).
// rules: STN-150
// expect: not-stone: loans: operands 's' and 's[*]' of the call to 'std::basic_string<char>::replace' may be the same object and one is changed
void c_str_self() {
  std::string s = "ab";
  s.replace(0, 1, s.c_str());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"iter_literal_n", [] { iter_literal_n(); return 0; }},
    {"iter_literal_nul", [] { iter_literal_nul(); return 0; }},
    {"iter_literal_inner_nul", [] { iter_literal_inner_nul(); return 0; }},
    {"iter_list", [] { iter_list(); return 0; }},
    {"iter_view", [] { iter_view("xyz"); return 0; }},
    {"iter_iters", [] { iter_iters("xyz"); return 0; }},
    {"iter_vector", [] { iter_vector({'x', 'y', 'z'}); return 0; }},
    {"pos_literal_n", [] { pos_literal_n(); return 0; }},
    {"pos_view", [] { pos_view("xyz"); return 0; }},
    {"c_str_whole", [] { c_str_whole(); return 0; }},
    {"c_str_count", [] { c_str_count(); return 0; }},
    {"data_with_nul", [] { data_with_nul(); return 0; }},
    {"c_str_param", [] { return c_str_param("xyz", 2) == 2u ? 0 : 1; }})
#endif
