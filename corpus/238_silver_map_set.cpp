// pork-args: --silver --vector-bound 4 --vector-growth=0
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
//
// SLV-58: std::map, std::set och std::unordered_map med fasta platser.
// Funktionerna ger 1 om modellen stämmer och delar annars med noll.

#include <map>
#include <set>
#include <string>
#include <unordered_map>

// rules: SLV-58
// expect: silver: assuming
int lookup(const std::map<int, int>& m, int k) {
  auto it = m.find(k);
  return it == m.end() ? 0 : it->second % 10;
}

// rules: SLV-58
// expect: stone: not silver: precondition of 'std::map::iterator::operator*': it != end()
int lookup_unchecked(const std::map<int, int>& m) { return m.find(1000)->second; }

// rules: SLV-58
// expect: silver: assuming
int put_then_at(std::map<int, int> m, int k) {
  if (m.size() >= 4) return 1;
  m[k] = 5;
  return 10 / (m.at(k) - 4);
}

// rules: SLV-58
// expect: stone: not silver: std::map::at throws std::out_of_range: no such key
int at_missing(std::map<int, int> m) {
  m.clear();
  return m.at(1);
}

// rules: SLV-58
// expect: stone: not silver: std::map may grow beyond 4 elements
void grows(std::map<int, int>& m, int k) { m[k] = 1; }

// En referens överlever insättningar: elementen flyttas inte.
// rules: SLV-58
// expect: silver: assuming
int reference_stays(std::map<int, int> m) {
  m.clear();
  int& r = m[1];
  r = 3;
  m[2] = 2;
  m[0] = 2;
  return 10 / (r - 2);
}

// rules: SLV-58
// expect: silver: assuming
int ascending_order(std::set<int> s) {
  s.clear();
  s.insert(3);
  s.insert(1);
  s.insert(2);
  auto it = s.begin();
  ++it;
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte std::map/std::set; Silver bevisar att grenen inte nås
  return *s.begin() == 1 && *it == 2 ? 1 : 10 / z;
}

// rules: SLV-58
// expect: silver: assuming
int sum_unique(std::set<int> s) {
  s.clear();
  s.insert(5);
  s.insert(2);
  bool again = s.insert(5).second;
  int t = 0;
  for (int x : s) t += x;
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte std::map/std::set; Silver bevisar att grenen inte nås
  return t == 7 && s.size() == 2 && !again ? 1 : 10 / z;
}

// rules: SLV-58
// expect: silver: assuming
int erase_next(std::map<int, int> m) {
  m.clear();
  m[1] = 1;
  m[2] = 2;
  m[3] = 3;
  auto at2 = m.find(2);
  auto it = m.erase(at2);
  bool next = it != m.end() && it->first == 3;
  auto none = m.erase(7);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte std::map; Silver bevisar att grenen inte nås
  return next && none == 0 && m.size() == 2 ? 1 : 10 / z;
}

// rules: SLV-58
// expect: silver: assuming
int assign_or_keep(std::map<int, int> m) {
  m.clear();
  m.insert_or_assign(1, 4);
  m.insert_or_assign(1, 6);
  m.emplace(1, 9);
  int z = 0;
  // analyzer: core.DivideZero: CSA modellerar inte std::map/std::set; Silver bevisar att grenen inte nås
  return m.at(1) == 6 && m.size() == 1 ? 1 : 10 / z;
}

// rules: SLV-58
// expect: silver: assuming
int by_name(const std::map<std::string, int>& m) {
  auto it = m.find("a");
  return it == m.end() ? 0 : it->second % 10;
}

// rules: SLV-58
// expect: silver: assuming
int hashed(std::unordered_map<int, int> m, int k) {
  if (m.size() >= 4) return 1;
  m[k] = 2;
  int v = m[k];
  return 10 / v;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
#include <stdexcept>
PORK_RUN_CASES(
    {"lookup", [] { return lookup({{1, 12}}, 1) == 2 ? 0 : 1; }},
    {"lookup_unchecked", [] { return lookup_unchecked({}); }},
    {"put_then_at", [] { return put_then_at({}, 3) == 10 ? 0 : 1; }},
    {"at_missing", [] {
       try { return at_missing({}); } catch (const std::out_of_range&) { return 0; }
     }},
    {"grows", [] { std::map<int, int> m; grows(m, 1); return m.size() == 1 ? 0 : 1; }},
    {"reference_stays", [] { return reference_stays({}) == 10 ? 0 : 1; }},
    {"ascending_order", [] { return ascending_order({}) == 1 ? 0 : 1; }},
    {"sum_unique", [] { return sum_unique({}) == 1 ? 0 : 1; }},
    {"erase_next", [] { return erase_next({}) == 1 ? 0 : 1; }},
    {"assign_or_keep", [] { return assign_or_keep({}) == 1 ? 0 : 1; }},
    {"by_name", [] { return by_name({{"a", 13}}) == 3 ? 0 : 1; }},
    {"hashed", [] { return hashed({}, 1) == 5 ? 0 : 1; }})
#endif
