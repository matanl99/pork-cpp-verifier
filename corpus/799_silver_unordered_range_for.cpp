// pork-args: --silver --vector-bound 4 --vector-growth=0
// std-trust: builtin
//
// SLV-58: a range-for over an unordered container visits its elements in an
// unspecified order, so the proof covers every order: a result that holds
// whatever the order is proved, one that depends on it is not.

#include <cassert>
#include <climits>
#include <unordered_map>
#include <unordered_set>

// rules: SLV-58
// expect: silver: assuming
int map_sum() {
  std::unordered_map<int, int> m;
  m.emplace(1, 3);
  m.emplace(2, 5);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 8);
  return n;
}

// rules: SLV-58
// expect: silver: assuming
int map_sum_reversed() {
  std::unordered_map<int, int> m;
  m.emplace(2, 5);
  m.emplace(1, 3);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 8);
  return n;
}

// rules: SLV-58
// expect: stone: not silver: assertion
int map_sum_wrong() {
  std::unordered_map<int, int> m;
  m.emplace(1, 3);
  m.emplace(2, 5);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 15);
  return n;
}

// The first key visited is not fixed.
// rules: SLV-58
// expect: stone: not silver: assertion
int first_key() {
  std::unordered_map<int, int> m{{1, 3}, {2, 5}};
  int first = 0;
  for (const auto& e : m) {
    first = e.first;
    break;
  }
  assert(first == 1);
  return first;
}

// Either key may come first, but one of the two does.
// rules: SLV-58
// expect: silver: assuming
int first_key_one_of() {
  std::unordered_map<int, int> m{{1, 3}, {2, 5}};
  int first = 0;
  for (const auto& e : m) {
    first = e.first;
    break;
  }
  assert(first == 1 || first == 2);
  return first;
}

// A result that depends on the order.
// rules: SLV-58
// expect: stone: not silver: assertion
int order_matters() {
  std::unordered_set<int> s{1, 2};
  int n = 0;
  for (int x : s) n = n * 10 + x;
  assert(n == 12);
  return n;
}

// Overflow in some order is a finding, even if another order has none.
// rules: SLV-58
// expect: stone: not silver: arithmetic overflow on signed +
int overflow_in_some_order() {
  std::unordered_set<int> s{INT_MAX, -1, 1};
  int n = 0;
  for (int x : s) n += x;
  return n;
}

// Each element exactly once.
// rules: SLV-58
// expect: silver: assuming
int count_visits(const std::unordered_set<int>& s) {
  int n = 0;
  for (int x : s) {
    (void)x;
    ++n;
  }
  assert(n == static_cast<int>(s.size()));
  return n;
}

// rules: SLV-58
// expect: silver: assuming
int multiset_sum() {
  std::unordered_multiset<int> s{3, 1, 3, 2};
  int n = 0;
  for (int x : s) n += x;
  assert(n == 9);
  return n;
}

// rules: SLV-58
// expect: silver: assuming
int multimap_sum() {
  std::unordered_multimap<int, int> m;
  m.emplace(1, 3);
  m.emplace(2, 5);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 15);
  return n;
}

// rules: SLV-58
// expect: stone: not silver: assertion
int multimap_sum_wrong() {
  std::unordered_multimap<int, int> m;
  m.emplace(1, 3);
  m.emplace(2, 5);
  m.emplace(1, 7);
  int n = 0;
  for (const auto& e : m) n += e.second;
  assert(n == 8);
  return n;
}

// Writing through the loop variable.
// rules: SLV-58
// expect: silver: assuming
int doubled() {
  std::unordered_map<int, int> m{{1, 3}, {2, 5}};
  for (auto& e : m) e.second *= 2;
  assert(m.at(1) == 6 && m.at(2) == 10);
  return m.at(1);
}
