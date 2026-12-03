// STN-150: s.replace(i1, i2, ...) med en ersättning som inte är ett
// iteratorpar ([string.replace]: str, s, (s, n), (n, c), il): [i1, i2) är ett
// intervall i s. Övriga argument får inte referera in i s (den försiktiga
// regeln; standarden säger inget uttryckligt).
// SLV-80: replace(i1, i2, str), (i1, i2, "literal") och (i1, i2, n, c) är
// replace(i1 - begin(), i2 - i1, ...), med förvillkoret i1 <= i2.
// pork-args: --silver
#include <cassert>
#include <string>
#include <pork/annotations.hpp>

// --- godtas ------------------------------------------------------------------

// rules: STN-150, SLV-80
// expect: silver: assuming
void literal() {
  std::string s = "abc";
  s.replace(s.begin() + 1, s.begin() + 2, "XY");
  assert(s == "aXYc");
}

// rules: STN-150, SLV-80
// expect: silver: assuming
void whole(const std::string& t) {
  PORK_PRE(t.size() <= 8);
  std::string s = "hello";
  s.replace(s.begin(), s.end(), t);
  assert(s == t);
}

// rules: STN-150, SLV-80
// expect: silver: assuming
void fill() {
  std::string s = "abcd";
  s.replace(s.begin() + 1, s.end() - 1, 3, 'z');
  assert(s == "azzzd");
}

// rules: STN-150, SLV-80
// expect: silver: assuming
unsigned empty_range(const std::string& t) {
  PORK_PRE(t.size() <= 8);
  std::string s = "ab";
  s.replace(s.end(), s.end(), t);
  return static_cast<unsigned>(s.size());
}

// Pekaren s i (i1, i2, s, n) är Stone men översätts inte.
// rules: STN-150
// expect: stone: not silver: cannot translate to C: std::string::replace with these arguments
unsigned from_pointer(const std::string& t) {
  std::string s = "ab";
  s.replace(s.begin(), s.end(), t.c_str(), 1);
  return static_cast<unsigned>(s.size());
}

// --- fynd i Silver -----------------------------------------------------------

// rules: STN-150, SLV-80
// expect: stone: not silver: precondition of 'std::string::replace': [i1, i2) is a valid range
unsigned reversed() {
  std::string s = "abc";
  s.replace(s.begin() + 2, s.begin() + 1, "x");
  return static_cast<unsigned>(s.size());
}

// rules: STN-150, SLV-80
// expect: stone: not silver: assertion 's == "ab"'
void wrong() {
  std::string s = "abc";
  s.replace(s.begin(), s.begin() + 1, "");
  assert(s == "ab");
}

// --- avvisas i Stone ---------------------------------------------------------

// Ersättningen är strängen själv.
// rules: STN-150
// expect: not-stone: loans: operands 's' and 's' of the call to 'std::basic_string<char>::replace' may be the same object and one is changed
unsigned from_self() {
  std::string s = "ab";
  s.replace(s.begin(), s.end(), s);
  return static_cast<unsigned>(s.size());
}

// En pekare in i strängen som ersättning.
// rules: STN-150
// expect: not-stone: loans: operands 's' and 's[*]' of the call to 'std::basic_string<char>::replace' may be the same object and one is changed
unsigned from_own_pointer() {
  std::string s = "ab";
  s.replace(s.begin(), s.end(), s.c_str(), 1);
  return static_cast<unsigned>(s.size());
}

// i2 ska peka in i s.
// rules: STN-150, STN-74
// expect: not-stone: loans: the iterator argument of 'std::basic_string<char>::replace' must point into 's'
unsigned end_elsewhere(const std::string& t) {
  std::string s = "ab";
  s.replace(s.begin(), t.end(), "x");
  return static_cast<unsigned>(s.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"literal", [] { literal(); return 0; }},
    {"whole", [] { whole("xyz"); return 0; }},
    {"fill", [] { fill(); return 0; }},
    {"empty_range", [] { return empty_range("cd") == 4 ? 0 : 1; }},
    {"from_pointer", [] { return from_pointer("xyz") == 1 ? 0 : 1; }},
    {"wrong", [] { wrong(); return 0; }},
    {"from_self", [] { return from_self() == 2 ? 0 : 1; }},
    {"from_own_pointer", [] { return from_own_pointer() == 1 ? 0 : 1; }})
#endif
