// pork-args: --silver
// std-trust: builtin
//
// std::flat_map and std::flat_set as ordered associative containers.

#include <cassert>
#include <flat_map>
#include <flat_set>

// rules: SLV-186
// expect: silver: assuming
bool members() {
  std::flat_map<int, int> m{{3, 30}, {1, 10}, {3, 99}};
  m[2] = 20;
  m.erase(1);
  std::flat_set<int> s{5, 1, 5};
  std::flat_multiset<int> ms{5, 1, 5};
  std::flat_multimap<int, int> mm{{1, 1}, {1, 2}};
  const bool ok = m.size() == 2 && m.at(3) == 30 && m.contains(2) && !m.contains(1) && s.size() == 2 &&
                  ms.count(5) == 2 && mm.size() == 2 && !s.empty();
  assert(ok);
  return ok;
}

// rules: SLV-186
// expect: stone: not silver: std::flat_map::at throws std::out_of_range
int at_missing() {
  std::flat_map<int, int> m{{1, 2}};
  return m.at(5);
}

// rules: SLV-186
// expect: stone: not silver: assertion 'ok'
bool duplicates_kept() {
  std::flat_set<int> s{1, 1};
  const bool ok = s.size() == 2;
  assert(ok);
  return ok;
}

// rules: SLV-186
// expect: stone: not silver (not supported): cannot translate to C: std::flat_set<int>::find, which gives an iterator
int find_gives_an_iterator() {
  std::flat_set<int> s{1, 2};
  return *s.find(2);
}

// rules: SLV-186
// expect: stone: not silver (not supported): cannot translate to C: range-for over a flat container
int range_for() {
  std::flat_set<int> s{1, 2};
  int t = 0;
  for (int x : s) t += x;
  return t;
}
