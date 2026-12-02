// pork-args: --silver
//
// SLV-54: find, rfind, contains, starts_with, ends_with, relationsoperatorer
// och substr på std::string och std::string_view. Bevisen hänger på att
// modellen ger rätt svar: index från find används som index, längden från
// substr som index.

#include <string>
#include <string_view>

// rules: SLV-54
// expect: silver: assuming
char find_checked(const std::string& s) {
  auto i = s.find('a');
  return i == std::string::npos ? 0 : s[i];
}

// rules: SLV-54
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size()
char find_unchecked(const std::string& s) { return s[s.find('a')]; }

// rules: SLV-54
// expect: silver: assuming
char find_from(const std::string& s, unsigned pos) {
  auto i = s.find("ab", pos);
  return i == std::string::npos ? 0 : s[i + 1];
}

// rules: SLV-54
// expect: silver: assuming
char rfind_pair(const std::string& s) {
  auto i = s.rfind("ab");
  return i == std::string::npos ? 0 : s[i + 1];
}

// "ab" sist: i + 2 == size(), och s[size()] på en const sträng är '\0' (SLV-35).
// rules: SLV-54
// expect: silver: assuming
char rfind_past(const std::string& s) {
  auto i = s.rfind("ab");
  return i == std::string::npos ? 0 : s[i + 2];
}

// rules: SLV-54
// expect: silver: assuming
char view_prefix(std::string_view v) { return v.starts_with("ab") ? v[1] : 0; }

// rules: SLV-54
// expect: stone: not silver: precondition of 'std::string_view::operator[]': index < size()
char view_prefix_short(std::string_view v) { return v.starts_with("ab") ? v[2] : 0; }

// rules: SLV-54
// expect: silver: assuming
char view_suffix(std::string_view v) { return v.ends_with('z') ? v[v.size() - 1] : 0; }

// rules: SLV-54
// expect: silver: assuming
char view_contains(std::string_view v) { return v.contains("xy") ? v[1] : 0; }

// rules: SLV-54
// expect: silver: assuming
int view_rfind(std::string_view v) {
  auto i = v.rfind('q', 3);
  return i == std::string_view::npos ? -1 : static_cast<int>(i);
}

// rules: SLV-54
// expect: silver: assuming
int order(const std::string& a, const std::string& b) {
  if (a < b) return -1;
  if (b < a) return 1;
  return 0;
}

// rules: SLV-54
// expect: silver: assuming
bool view_order(std::string_view a, std::string_view b) { return a <= b && a >= "m"; }

// rules: SLV-54
// expect: silver: assuming
int substr_size(const std::string& s) {
  int x[4] = {};
  return s.size() > 5 ? x[s.substr(2, 3).size()] : 0;
}

// rules: SLV-54
// expect: stone: not silver: array index out of bounds
// expect[esbmc]: stone: not silver: array bounds violated
int substr_size_bad(const std::string& s) {
  int x[3] = {};
  return s.size() > 5 ? x[s.substr(2, 3).size()] : 0;
}

// rules: SLV-54
// expect: stone: not silver: std::string::substr throws std::out_of_range: pos > size()
int substr_past(const std::string& s) { return static_cast<int>(s.substr(3).size()); }

#ifdef PORK_RUN
#include <stdexcept>
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"find_checked", [] { return find_checked("xya") == 'a' && find_checked("xy") == 0 ? 0 : 1; }},
    {"find_unchecked", [] { return find_unchecked("xy") == 0 ? 0 : 1; }},
    {"find_from", [] { return find_from("abab", 1) == 'b' && find_from("ab", 1) == 0 ? 0 : 1; }},
    {"rfind_pair", [] { return rfind_pair("abxab") == 'b' ? 0 : 1; }},
    {"rfind_past", [] { return rfind_past("xab") == 0 && rfind_past("abx") == 'x' ? 0 : 1; }},
    {"view_prefix", [] { return view_prefix("abc") == 'b' && view_prefix("a") == 0 ? 0 : 1; }},
    {"view_prefix_short", [] { return view_prefix_short("ab") == 0 ? 0 : 1; }},
    {"view_suffix", [] { return view_suffix("az") == 'z' ? 0 : 1; }},
    {"view_contains", [] { return view_contains("axy") == 'x' ? 0 : 1; }},
    {"view_rfind", [] { return view_rfind("qqqqq") == 3 && view_rfind("q") == 0 ? 0 : 1; }},
    {"order", [] { return order("a", "b") == -1 && order("b", "a") == 1 && order("\xE9", "a") == 1 ? 0 : 1; }},
    {"view_order", [] { return view_order("m", "n") && !view_order("a", "b") ? 0 : 1; }},
    {"substr_size", [] { return substr_size("abcdefg") == 0 ? 0 : 1; }},
    {"substr_size_bad", [] { return substr_size_bad("abcdefg") == 0 ? 0 : 1; }},
    {"substr_past", [] {
       try { return substr_past("ab"); } catch (const std::out_of_range&) { return 0; }
     }})
#endif
