// pork-args: --silver --vector-bound 4 --vector-growth=0
// std-trust: builtin
//
// SLV-58: a std::set, std::map or unordered container built from a brace
// list is the empty container with the elements inserted in list order: a
// repeated key counts once, and for a map the first value of a key stays.

#include <cassert>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

// rules: SLV-58
// expect: silver: assuming
int listed_sum() {
  std::set<int> s{4, 2, 4, 1};
  int n = 0;
  for (int x : s) n += x;
  assert(n == 7);
  return n;
}

// The same elements through insert give the same set.
// rules: SLV-58
// expect: silver: assuming
int inserted_sum() {
  std::set<int> s;
  s.insert(4);
  s.insert(2);
  s.insert(4);
  s.insert(1);
  int n = 0;
  for (int x : s) n += x;
  assert(n == 7);
  return n;
}

// The repeated key is not counted twice.
// rules: SLV-58
// expect: stone: not silver: assertion
int listed_sum_wrong() {
  std::set<int> s{4, 2, 4, 1};
  int n = 0;
  for (int x : s) n += x;
  assert(n == 11);
  return n;
}

// rules: SLV-58
// expect: silver: assuming
bool listed_empty() {
  std::set<int> s{};
  std::set<int> t = {};
  assert(s.empty() && t.size() == 0);
  return s.empty();
}

// rules: SLV-58
// expect: silver: assuming
unsigned long only_repeats() {
  std::set<int> s{5, 5, 5};
  assert(s.size() == 1 && s.contains(5));
  return s.size();
}

// rules: SLV-58
// expect: stone: not silver: assertion
unsigned long only_repeats_wrong() {
  std::set<int> s{5, 5, 5};
  assert(s.size() == 3);
  return s.size();
}

// Ascending order whatever the list order.
// rules: SLV-58
// expect: silver: assuming
int smallest_first() {
  std::set<int> s{9, -3, 6};
  int first = *s.begin();
  assert(first == -3);
  return first;
}

// Values from parameters, so duplicates depend on the call.
// rules: SLV-58
// expect: silver: assuming
unsigned long distinct(int a, int b) {
  std::set<int> s{a, b, a};
  assert(s.size() == (a == b ? 1ul : 2ul));
  return s.size();
}

// rules: SLV-58
// expect: stone: not silver: assertion
unsigned long distinct_wrong(int a, int b) {
  std::set<int> s{a, b, a};
  assert(s.size() == 2);
  return s.size();
}

// Four keys fit the bound (--vector-bound 4, no growth); five do not.
// rules: SLV-58
// expect: silver: assuming
unsigned long at_bound() {
  std::set<int> s{0, 1, 2, 3, 3};
  assert(s.size() == 4);
  return s.size();
}

// rules: SLV-58
// expect: stone: not silver: std::set may grow beyond 4 elements
unsigned long over_bound() {
  std::set<int> s{0, 1, 2, 3, 4};
  return s.size();
}

// rules: SLV-58
// expect: silver: assuming
int map_listed() {
  std::map<int, int> m{{1, 10}, {2, 20}, {1, 30}};
  assert(m.size() == 2 && m.at(1) == 10);
  return m.at(1) + m.at(2);
}

// The first value of a repeated key stays.
// rules: SLV-58
// expect: stone: not silver: assertion
int map_listed_wrong() {
  std::map<int, int> m{{1, 10}, {2, 20}, {1, 30}};
  assert(m.at(1) == 30);
  return m.at(1);
}

// rules: SLV-58
// expect: silver: assuming
bool unordered_listed(int a) {
  std::unordered_set<int> s{3, 1, 3};
  std::unordered_map<int, int> m{{a, 1}, {2, 2}};
  assert(s.size() == 2 && m.contains(a) && m.at(2) == (a == 2 ? 1 : 2));
  return s.contains(a);
}
