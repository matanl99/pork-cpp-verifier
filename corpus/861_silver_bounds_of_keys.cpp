// pork-args: --silver
// std-trust: builtin
//
// lower_bound, upper_bound and equal_range on ordered associative
// containers: the first element in order not less than (greater than) the
// key, or end().

#include <cassert>
#include <map>
#include <set>

// rules: SLV-180
// expect: silver: assuming
int lower_bound_of_a_key(int k) {
  std::set<int> s{10, 20, 30};
  auto it = s.lower_bound(k);
  if (k <= 10) assert(*it == 10);
  if (k > 10 && k <= 20) assert(*it == 20);
  if (k > 30) assert(it == s.end());
  return 0;
}

// rules: SLV-180
// expect: stone: not silver (error): assertion
int upper_bound_is_after_the_key() {
  std::set<int> s{10, 20, 30};
  assert(*s.upper_bound(10) == 10);
  return 0;
}

// rules: SLV-180
// expect: silver: assuming
int upper_bound_of_a_map() {
  std::map<int, int> m{{1, 5}, {3, 7}};
  auto it = m.upper_bound(1);
  assert(it->first == 3 && it->second == 7 && m.upper_bound(3) == m.end());
  return it->second;
}

// rules: SLV-180
// expect: silver: assuming
int equal_range_of_a_missing_key() {
  std::multiset<int> s{1, 3};
  auto r = s.equal_range(2);
  assert(r.first == r.second && *r.first == 3);
  return 0;
}

// rules: SLV-180
// expect: silver: assuming
int equal_range_of_equal_keys() {
  std::multimap<int, int> m{{2, 1}, {2, 2}, {1, 0}};
  auto r = m.equal_range(2);
  assert(r.first->second == 1);
  auto j = r.first;
  ++j;
  assert(j->second == 2);
  ++j;
  assert(j == r.second && r.second == m.end());
  return 0;
}

// rules: SLV-180
// expect: silver: assuming
int bound_of_any_set(const std::set<int>& s, int k) {
  auto it = s.lower_bound(k);
  if (it != s.end()) assert(*it >= k);
  return 0;
}
