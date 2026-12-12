// pork-args: --silver --vector-growth=0 --silver-timeout=30
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
//
// SLV-55: erase och insert med iteratorer, std::erase, std::erase_if,
// min_element, max_element, och std::string::erase/insert med positioner.
// Varje godkänd funktion ger 1 om modellen stämmer och delar annars med noll.

#include <algorithm>
#include <string>
#include <vector>

// rules: SLV-55
// expect: silver: assuming
int erase_middle(std::vector<int> v) {
  if (v.size() != 3) return 1;
  int c = v[2];
  auto it = v.erase(v.begin() + 1);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 2 && v[1] == c && *it == c ? 1 : 10 / z;
}

// rules: SLV-55
// expect: silver: assuming
int erase_range(std::vector<int> v) {
  if (v.size() != 4) return 1;
  int d = v[3];
  auto it = v.erase(v.begin(), v.begin() + 2);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 2 && v[1] == d && it == v.begin() ? 1 : 10 / z;
}

// rules: SLV-55
// expect: stone: not silver: precondition of 'std::vector::erase': pos != end()
void erase_end(std::vector<int>& v) { v.erase(v.end()); }

// rules: SLV-55
// expect: stone: not silver: precondition of 'std::vector::erase': [first, last) is a valid range
void erase_reversed(std::vector<int>& v) {
  if (v.size() >= 2) v.erase(v.begin() + 1, v.begin());
}

// Värdet läses före flytten: x får vara ett element i v.
// rules: SLV-55, STN-138
// expect: silver: assuming
int insert_own(std::vector<int> v) {
  if (v.size() != 2) return 1;
  int a = v[0], b = v[1];
  auto it = v.insert(v.begin(), v.back());
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return v.size() == 3 && v[0] == b && v[1] == a && v[2] == b && it == v.begin() ? 1 : 10 / z;
}

// rules: SLV-55
// expect: stone: not silver: std::vector may grow beyond
void insert_grows(std::vector<int>& v) { v.insert(v.end(), 1); }

// rules: SLV-55
// expect: silver: assuming
int remove_negative(std::vector<int> v) {
  if (v.size() != 3) return 1;
  int b = v[1];
  auto n = std::erase_if(v, [](int x) { return x < 0; });
  int z = 0;
  bool gone = (v.empty() || v[0] >= 0) && (v.size() < 2 || v[1] >= 0);
  return n + v.size() == 3 && gone && (v.size() != 3 || v[1] == b) ? 1 : 10 / z;
}

// rules: SLV-55
// expect: silver: assuming
int remove_zero(std::vector<int> v) {
  if (v.size() != 2) return 1;
  auto n = std::erase(v, 0);
  int z = 0;
  return n + v.size() == 2 && (v.empty() || v[0] != 0) ? 1 : 10 / z;
}

// rules: SLV-55
// expect: silver: assuming
int largest_first(std::vector<int> v) {
  if (v.size() != 3) return 1;
  auto it = std::max_element(v.begin(), v.end());
  int z = 0;
  bool largest = *it >= v[0] && *it >= v[1] && *it >= v[2];
  bool first = !(v[0] == v[1] && v[0] >= v[2]) || it == v.begin();
  return largest && first ? 1 : 10 / z;
}

// rules: SLV-55
// expect: stone: not silver: precondition of 'std::vector::iterator::operator*': it != end()
int smallest_unchecked(const std::vector<int>& v) { return *std::min_element(v.begin(), v.end()); }

// rules: SLV-55
// expect: silver: assuming
int string_erase(std::string s) {
  if (s.size() != 4) return 1;
  char d = s[3];
  s.erase(1, 2);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 2 && s[1] == d ? 1 : 10 / z;
}

// rules: SLV-55
// expect: stone: not silver: std::string::erase throws std::out_of_range: pos > size()
void string_erase_past(std::string& s) { s.erase(5, 1); }

// rules: SLV-55
// expect: silver: assuming
int string_insert(std::string s) {
  if (s.size() != 2) return 1;
  char a = s[0], b = s[1];
  s.insert(1, "xy");
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 4 && s[0] == a && s[1] == 'x' && s[2] == 'y' && s[3] == b ? 1 : 10 / z;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
#include <stdexcept>
PORK_RUN_CASES(
    {"erase_middle", [] { return erase_middle({1, 2, 3}) == 1 ? 0 : 1; }},
    {"erase_range", [] { return erase_range({1, 2, 3, 4}) == 1 ? 0 : 1; }},
    {"erase_end", [] { std::vector<int> v{1}; erase_end(v); return 0; }},
    {"erase_reversed", [] { std::vector<int> v{1, 2}; erase_reversed(v); return 0; }},
    {"insert_own", [] { return insert_own({1, 2}) == 1 ? 0 : 1; }},
    {"insert_grows", [] { std::vector<int> v; insert_grows(v); return v.size() == 1 ? 0 : 1; }},
    {"remove_negative", [] { return remove_negative({-1, 2, -3}) == 1 ? 0 : 1; }},
    {"remove_zero", [] { return remove_zero({0, 5}) == 1 ? 0 : 1; }},
    {"largest_first", [] { return largest_first({3, 3, 1}) == 1 ? 0 : 1; }},
    {"smallest_unchecked", [] { return smallest_unchecked({}); }},
    {"string_erase", [] { return string_erase("abcd") == 1 ? 0 : 1; }},
    {"string_erase_past", [] {
       std::string s = "ab";
       try { string_erase_past(s); } catch (const std::out_of_range&) { return 0; }
       return 1;
     }},
    {"string_insert", [] { return string_insert("ab") == 1 ? 0 : 1; }})
#endif
