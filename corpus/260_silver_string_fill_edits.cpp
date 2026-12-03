// pork-args: --silver
//
// SLV-73: std::string::insert(pos, n, c), replace(pos, count, n, c) (n kopior
// av c) och replace(pos, count, str, pos2, count2) (str.substr(pos2, count2)),
// [string.insert], [string.replace]. Varje godkänd funktion ger 1 om modellen
// stämmer och delar annars med noll.

#include <string>

// rules: SLV-73
// expect: silver: assuming
int insert_fill(std::string s) {
  if (s.size() != 2) return 1;
  char a = s[0];
  s.insert(1, 3, 'x');
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 5 && s[0] == a && s[1] == 'x' && s[3] == 'x' ? 1 : 10 / z;
}

// rules: SLV-73
// expect: stone: not silver: std::string::insert throws std::out_of_range: pos > size()
void insert_fill_past(std::string& s) { s.insert(s.size() + 1, 1, 'x'); }

// Längden kan gå över gränsen.
// rules: SLV-73
// expect: stone: not silver: std::string may grow beyond
void insert_fill_many(std::string& s, unsigned n) { s.insert(0, n, 'x'); }

// rules: SLV-73
// expect: silver: assuming
int replace_fill(std::string s) {
  if (s.size() != 4) return 1;
  char d = s[3];
  s.replace(1, 2, 1, 'y');
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 3 && s[1] == 'y' && s[2] == d ? 1 : 10 / z;
}

// count längre än resten: byter till slutet.
// rules: SLV-73
// expect: silver: assuming
int replace_fill_tail(std::string s) {
  if (s.size() != 3) return 1;
  s.replace(1, 100, 2, 'q');
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 3 && s[2] == 'q' ? 1 : 10 / z;
}

// rules: SLV-73
// expect: silver: assuming
int replace_substring(std::string s, const std::string& t) {
  if (s.size() != 3 || t.size() != 4) return 1;
  char b = t[2];
  s.replace(0, 1, t, 2, 1);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 3 && s[0] == b ? 1 : 10 / z;
}

// Utan count2: resten av t.
// rules: SLV-73
// expect: silver: assuming
int replace_substring_rest(std::string s, const std::string& t) {
  if (s.size() != 2 || t.size() != 4) return 1;
  s.replace(2, 0, t, 1);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte behållaren; Silver bevisar att grenen inte nås
  return s.size() == 5 && s[4] == t[3] ? 1 : 10 / z;
}

// rules: SLV-73
// expect: stone: not silver: std::string::replace throws std::out_of_range: pos2 > str.size()
void replace_substring_past(std::string& s, const std::string& t) {
  if (s.empty()) return;
  s.replace(0, 1, t, t.size() + 1, 1);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"insert_fill", [] { return insert_fill("ab") == 1 ? 0 : 1; }},
    {"insert_fill_past", [] { std::string s = "a"; insert_fill_past(s); return 0; }},
    {"insert_fill_many", [] { std::string s; insert_fill_many(s, 40); return s.size() == 40 ? 0 : 1; }},
    {"replace_fill", [] { return replace_fill("abcd") == 1 ? 0 : 1; }},
    {"replace_fill_tail", [] { return replace_fill_tail("abc") == 1 ? 0 : 1; }},
    {"replace_substring", [] { return replace_substring("abc", "wxyz") == 1 ? 0 : 1; }},
    {"replace_substring_rest", [] { return replace_substring_rest("ab", "wxyz") == 1 ? 0 : 1; }},
    {"replace_substring_past", [] { std::string s = "a"; replace_substring_past(s, "xy"); return 0; }})
#endif
