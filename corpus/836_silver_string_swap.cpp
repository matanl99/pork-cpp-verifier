// pork-args: --silver --vector-bound 8 --vector-growth=0
//
// s.swap(t) exchanges two strings, v.swap(w) two views (SLV-35): lengths and
// characters change places, and a view keeps viewing the characters it
// viewed.
// std-trust: builtin

#include <cassert>
#include <string>
#include <string_view>

// rules: SLV-35
// expect: silver: assuming
int strings_swapped() {
  std::string s("ABCA");
  std::string other("XY");
  s.swap(other);
  assert(s == "XY" && other == "ABCA");
  return 1;
}

// rules: SLV-35
// expect: stone: not silver (error): assertion
int strings_swapped_wrong() {
  std::string s("ABCA");
  std::string other("XY");
  s.swap(other);
  assert(s.size() == 4);
  return 1;
}

// rules: SLV-35
// expect: silver: assuming
int views_swapped() {
  std::string_view s("ABCA");
  std::string_view other("XY");
  s.swap(other);
  assert(s.size() == 2 && other.size() == 4 && s[1] == 'Y' && other[3] == 'A');
  return 1;
}

// The views keep viewing their strings: a view of a after the swap reads a.
// rules: SLV-35
// expect: silver: assuming
int views_follow_storage(const std::string& a, const std::string& b) {
  std::string_view v(a);
  std::string_view w(b);
  v.swap(w);
  assert(v.size() == b.size() && w.size() == a.size());
  assert(v.empty() || v[0] == b[0]);
  return 1;
}
