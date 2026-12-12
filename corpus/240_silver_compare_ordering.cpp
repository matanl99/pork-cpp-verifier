// pork-args: --silver --silver-timeout=30
//
// compare() på std::string och std::string_view (SLV-54) och <=> med
// std::strong_ordering (SLV-60). Bevisen med `10 / z` hänger på att modellen
// ger rätt ordning; beloppet från compare() är ospecificerat.

#include <compare>
#include <string>
#include <string_view>

// rules: SLV-54
// expect: silver: assuming
int compare_order() {
  std::string a = "ab", b = "b";
  int z = 0;
  return a.compare(b) < 0 && b.compare(a) > 0 && a.compare(a) == 0 ? 1 : 10 / z;
}

// Tecken över 127 jämförs som unsigned char.
// rules: SLV-54
// expect: silver: assuming
int compare_literal() {
  std::string s = "ab";
  int z = 0;
  return s.compare("ab") == 0 && s.compare("a") > 0 && s.compare("\xE9") < 0 ? 1 : 10 / z;
}

// rules: SLV-54
// expect: silver: assuming
int compare_view() {
  std::string_view v = "abc";
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte vyns jämförelse; Silver bevisar att grenen inte nås
  return v.compare("abd") < 0 && v.compare(v) == 0 ? 1 : 10 / z;
}

// compare(pos, n, x) jämför substr(pos, n).
// rules: SLV-54
// expect: silver: assuming
int compare_part() {
  std::string s = "xabc";
  int z = 0;
  return s.compare(1, 2, "ab") == 0 && s.compare(1, 9, "abc") == 0 && s.compare(4, 1, "") == 0 ? 1 : 10 / z;
}

// rules: SLV-54, SLV-43
// expect: silver: assuming
// expect: stone: not silver: std::string::compare throws std::out_of_range: pos > size()
int compare_past(const std::string& s) { return s.compare(5, 1, "a") == 0 ? 1 : 0; }

// Beloppet är ospecificerat: libstdc++ ger ofta -1, men inte alltid.
// rules: SLV-54
// expect: stone: not silver: division by zero
int compare_minus_one(const std::string& s, const std::string& t) {
  int z = 0;
  return s.compare(t) == -1 || s.compare(t) >= 0 ? 1 : 10 / z;
}

// rules: SLV-60
// expect: silver: assuming
int string_spaceship() {
  std::string a = "ab", b = "b";
  int z = 0;
  return (a <=> b) < 0 && 0 < (b <=> a) && (a <=> a) == std::strong_ordering::equal ? 1 : 10 / z;
}

// rules: SLV-60
// expect: silver: assuming
std::strong_ordering view_order(std::string_view a, std::string_view b) { return a <=> b; }

// rules: SLV-60
// expect: silver: assuming
int view_order_high() {
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte std::strong_ordering; Silver bevisar att grenen inte nås
  return view_order("\xE9", "a") == std::strong_ordering::greater && (view_order("a", "a") != 0) == false ? 1 : 10 / z;
}

// rules: SLV-60
// expect: silver: assuming
int int_spaceship() {
  unsigned a = 0, b = 4000000000u;
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte std::strong_ordering; Silver bevisar att grenen inte nås
  return (1 <=> 2) < 0 && (2 <=> 1) == std::strong_ordering::greater && (a <=> b) < 0 ? 1 : 10 / z;
}

// Ett argument av ordningstyp är less, equal eller greater.
// rules: SLV-60
// expect: silver: assuming
int ordering_param(std::strong_ordering o) {
  int z = 0;
  return o < 0 || o == 0 || o > 0 ? 1 : 10 / z;
}

// rules: SLV-60
// expect: stone: not silver: division by zero
int ordering_param_missing(std::strong_ordering o) {
  int z = 0;
  return o < 0 || o == 0 ? 1 : 10 / z;
}

// En förvald operator<=> jämför fält för fält; clang skriver kroppen.
struct Point {
  int x;
  int y;
  // rules: SLV-60
  // expect: silver: assuming
  auto operator<=>(const Point&) const = default;
};

// rules: SLV-60
// expect: silver: assuming
int point_order() {
  Point a{0, 9}, b{1, 0}, c{1, 3};
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte den förvalda operator<=>; Silver bevisar att grenen inte nås
  return a < b && b < c && !(c < b) && !(a < a) ? 1 : 10 / z;
}

#ifdef PORK_RUN
#include <stdexcept>
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"compare_order", [] { return compare_order() == 1 ? 0 : 1; }},
    {"compare_literal", [] { return compare_literal() == 1 ? 0 : 1; }},
    {"compare_view", [] { return compare_view() == 1 ? 0 : 1; }},
    {"compare_part", [] { return compare_part() == 1 ? 0 : 1; }},
    {"compare_past", [] {
       try { return compare_past("ab"); } catch (const std::out_of_range&) { return 0; }
     }},
    {"compare_minus_one", [] { return compare_minus_one("a", "b") == 1 ? 0 : 1; }},
    {"string_spaceship", [] { return string_spaceship() == 1 ? 0 : 1; }},
    {"view_order", [] { return view_order("a", "b") < 0 ? 0 : 1; }},
    {"view_order_high", [] { return view_order_high() == 1 ? 0 : 1; }},
    {"int_spaceship", [] { return int_spaceship() == 1 ? 0 : 1; }},
    {"ordering_param", [] { return ordering_param(std::strong_ordering::greater) == 1 ? 0 : 1; }},
    {"ordering_param_missing", [] { return ordering_param_missing(std::strong_ordering::less) == 1 ? 0 : 1; }},
    {"point_order", [] { return point_order() == 1 ? 0 : 1; }})
#endif
