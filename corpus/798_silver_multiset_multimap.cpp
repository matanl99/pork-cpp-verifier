// pork-args: --silver --vector-bound 4 --vector-growth=0
// std-trust: builtin
//
// SLV-58: std::multiset and std::multimap keep every inserted element, equal
// keys in insertion order; the unordered forms without iteration.

#include <cassert>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

// rules: SLV-58
// expect: silver: assuming
int multiset_sum() {
  std::multiset<int> s{3, 1, 3, 2};
  int n = 0;
  for (int x : s) n += x;
  assert(n == 9 && s.size() == 4 && s.count(3) == 2);
  return n;
}

// Each occurrence counts.
// rules: SLV-58
// expect: stone: not silver: assertion
int multiset_sum_wrong() {
  std::multiset<int> s{3, 1, 3, 2};
  int n = 0;
  for (int x : s) n += x;
  assert(n == 6);
  return n;
}

// rules: SLV-58
// expect: silver: assuming
int multimap_sum() {
  std::multimap<int, int> m;
  m.emplace(1, 3);
  m.emplace(2, 5);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 15 && m.count(1) == 2);
  return n;
}

// rules: SLV-58
// expect: stone: not silver: assertion
int multimap_sum_wrong() {
  std::multimap<int, int> m;
  m.emplace(1, 3);
  m.emplace(2, 5);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 8);
  return n;
}

// Equal keys come in insertion order, before the larger key.
// rules: SLV-58
// expect: silver: assuming
int equal_keys_in_order() {
  std::multimap<int, int> m{{2, 5}, {1, 3}, {1, 7}};
  auto it = m.begin();
  int a = it->second;
  ++it;
  int b = it->second;
  ++it;
  int c = it->second;
  assert(a == 3 && b == 7 && c == 5);
  return a;
}

// rules: SLV-58
// expect: stone: not silver: assertion
int equal_keys_in_order_wrong() {
  std::multimap<int, int> m{{2, 5}, {1, 3}, {1, 7}};
  int a = m.begin()->second;
  assert(a == 7);
  return a;
}

// rules: SLV-58
// expect: silver: assuming
unsigned long empty_multi() {
  std::multiset<int> s;
  std::multimap<int, int> m{};
  assert(s.empty() && m.size() == 0 && s.count(1) == 0);
  return s.size();
}

// Erasing through an iterator removes one occurrence; by key, all of them.
// rules: SLV-58
// expect: silver: assuming
unsigned long erase_one_and_all() {
  std::multiset<int> s{1, 1, 2, 2};
  s.erase(s.begin());
  assert(s.count(1) == 1 && s.size() == 3);
  unsigned long gone = s.erase(2);
  assert(gone == 2 && s.size() == 1);
  return s.size();
}

// rules: SLV-58
// expect: stone: not silver: assertion
unsigned long erase_one_wrong() {
  std::multiset<int> s{1, 1, 2};
  s.erase(s.begin());
  assert(s.count(1) == 0);
  return s.size();
}

// A parameter: the input may hold equal keys.
// rules: SLV-58
// expect: silver: assuming
unsigned long added(std::multiset<int> s, int k) {
  if (s.size() == 4) return 0;
  unsigned long before = s.count(k);
  s.insert(k);
  assert(s.count(k) == before + 1);
  return s.count(k);
}

// rules: SLV-58
// expect: stone: not silver: assertion
unsigned long added_wrong(std::multiset<int> s, int k) {
  if (s.size() == 4) return 0;
  s.insert(k);
  assert(s.count(k) == 1);
  return s.count(k);
}

// rules: SLV-58
// expect: stone: not silver: std::multiset may grow beyond 4 elements
unsigned long over_bound() {
  std::multiset<int> s{1, 1, 1, 1, 1};
  return s.size();
}

// find on equal keys may give either one.
// rules: SLV-58
// expect: stone: not silver: cannot translate to C: std::multimap::find (which of the equal keys
int found(const std::multimap<int, int>& m) {
  auto it = m.find(1);
  return it == m.end() ? 0 : 1;
}

// The unordered forms: insert, count, contains and erase, no iteration.
// rules: SLV-58
// expect: silver: assuming
unsigned long unordered_counts(int a) {
  std::unordered_multiset<int> s{3, 1, 3};
  std::unordered_multimap<int, int> m;
  m.emplace(a, 1);
  m.emplace(a, 2);
  assert(s.size() == 3 && s.count(3) == 2 && m.count(a) == 2 && m.contains(a));
  unsigned long gone = s.erase(3);
  assert(gone == 2 && s.size() == 1);
  return m.size();
}

// rules: SLV-58
// expect: stone: not silver: assertion
unsigned long unordered_counts_wrong() {
  std::unordered_multiset<int> s{3, 1, 3};
  assert(s.count(3) == 1);
  return s.size();
}
