// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <cassert>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <set>
#include <unordered_set>
#include <vector>

// rules: SLV-58
// expect: silver: assuming
void equal_keys() {
  const std::multiset<int> s{3, 5, 3};
  auto i = s.find(3);
  assert(i != s.end() && *i == 3);
  auto bounds = s.equal_range(3);
  auto n = std::distance(bounds.first, bounds.second);
  assert(n == 2);
}

// rules: SLV-58
// expect: stone: not silver: assertion
void unspecified() {
  std::multimap<int, int> m;
  m.emplace(1, 4);
  m.emplace(1, 9);
  auto i = m.find(1);
  assert(i->second == 4);
}

// rules: SLV-58
// expect: silver: assuming
void erase_found() {
  std::unordered_set<int> s{1, 2};
  auto it = s.find(2);
  s.erase(it);
  assert(s.size() == 1 && s.count(2) == 0);
}

// rules: SLV-58
// expect: stone: not silver: precondition
void missing() {
  std::unordered_set<int> s{1, 2};
  auto it = s.find(3);
  s.erase(it);
}

// rules: SLV-58
// expect: stone: not silver: precondition
int dereference() {
  std::multiset<int> s{1, 2};
  return *s.find(3);
}

// rules: SLV-84
// expect: silver: assuming
void copies() {
  std::vector<int> v{2, 5};
  auto it = v.insert(v.begin() + 1, 2, 9);
  assert(*it == 9 && v[2] == 9 && v[3] == 5);
  v.assign({7, 8});
  assert(v.size() == 2 && v[1] == 8);
}

// rules: SLV-84
// expect: silver: assuming
void front() {
  std::deque<int> d{7, 8};
  d.insert(d.begin(), {3, 4});
  assert(d.size() == 4 && d[0] == 3 && d[1] == 4);
}

// rules: SLV-84
// expect: silver
bool low(int x) { return x < 3; }

// rules: SLV-84
// expect: silver: assuming
void edits() {
  std::list<int> a{1, 4, 2, 6};
  auto n = a.remove_if(low);
  a.sort(std::greater<>{});
  assert(n == 2 && a.front() == 6 && a.back() == 4);
}

// rules: SLV-84
// expect: silver: assuming
void erased() {
  std::vector<int> a{1, 4, 2, 6};
  auto n = std::erase_if(a, low);
  assert(n == 2 && a[0] == 4 && a[1] == 6);
}

// rules: SLV-84
// expect: silver: assuming
void appended() {
  std::deque<int> a;
  int& x = a.emplace_back(3);
  x = 7;
  assert(a.back() == 7);
}

// rules: SLV-58
// expect: silver: assuming
void inserted() {
  std::map<int, int> rates;
  auto p = rates.emplace(8, 3);
  assert(p.second && p.first->second == 3);
  auto q = rates.insert_or_assign(8, 6);
  assert(!q.second && q.first->second == 6);
}

// rules: SLV-58
// expect: silver: assuming
void duplicate() {
  std::unordered_set<int> s{9};
  auto r = s.insert(9);
  assert(!r.second && *r.first == 9);
}

// rules: SLV-58
// expect: stone: not silver: assertion
void not_added() {
  std::set<int> s{5};
  auto r = s.insert(5);
  assert(r.second);
}
