// pork-args: --silver
// std: c++26
// std-trust: builtin
//
// SLV-186: a range-for over a flat set gives its keys in order, as over a
// std::set; a member whose iterator result is discarded is translated.

#include <flat_map>
#include <flat_set>

// rules: SLV-186
// expect: silver: assuming
int keys_in_order() {
  std::flat_set<int> s;
  s.insert(3);
  s.insert(1);
  s.insert(3);
  int total = 0, prev = -1, steps = 0;
  for (int x : s) {
    steps += (x > prev ? 1 : 0);
    prev = x;
    total += x;
  }
  return 10 / (total - 4 + steps - 1);
}

// rules: SLV-186, SLV-6
// expect: stone: not silver: division by zero
int keys_that_cancel() {
  std::flat_set<int> s;
  s.insert(2);
  s.insert(-2);
  int total = 0;
  for (int x : s) total += x;
  return 10 / total;
}

// rules: SLV-186
// expect: stone: not silver (not supported yet): Silver does not handle iterator operation
int multiset_insert() {
  std::flat_multiset<int> s;
  s.insert(2);
  return static_cast<int>(s.size());
}

// rules: STN-35
// expect: not-stone: range-for over std::flat_map<int, int>
int map_range_for() {
  std::flat_map<int, int> m;
  m[1] = 2;
  int total = 0;
  for (const auto& kv : m) total += kv.second;
  return total;
}

// rules: SLV-186
// expect: stone: not silver (not supported yet): Silver does not handle std::flat_set<int>::find, which gives an iterator
int find_used() {
  std::flat_set<int> s;
  s.insert(1);
  return s.find(1) != s.end() ? 1 : 0;
}
