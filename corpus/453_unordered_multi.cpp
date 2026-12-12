// STN-4, STN-35: std::multimap, std::multiset and the unordered containers
// are trusted value types like std::map and std::set; std.txt gives their
// loan roles (an insertion into an unordered container may rehash, which
// invalidates iterators but not references to elements, [unord.req.general]).
// The user's std::hash and operator== are code the container calls.
// std-trust: builtin

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

// rules: STN-4
// expect: stone: assuming
int count_twice(int x) {
  std::unordered_map<int, int> m;
  m[x] = 1;
  m.emplace(x + 1, 3);
  return static_cast<int>(m.size() + m.count(x));
}

// rules: STN-4, STN-35
// expect: stone: assuming
int word_total(const std::string& w) {
  std::unordered_map<std::string, int> m;
  ++m[w];
  int n = 0;
  for (const auto& [k, v] : m) n += v;
  return n;
}

// rules: STN-4, STN-35
// expect: stone: assuming
int sum_multi(int x) {
  std::multiset<int> s{x, x, 1};
  int n = 0;
  for (int e : s) n += e;
  return n;
}

// rules: STN-4
// expect: stone: assuming
int equal_keys(int x) {
  std::multimap<int, int> m;
  m.insert({x, 1});
  m.insert({x, 2});
  return static_cast<int>(m.count(x));
}

// A reference to an element survives a rehash.
// rules: STN-4, STN-62
// expect: stone: assuming
int keep_reference(std::unordered_map<int, int>& m) {
  int& r = m[1];
  m[2] = 5;
  return r;
}

// An iterator does not.
// rules: STN-62
// expect: not-stone: loans: changes 'm' while 'it' borrows
int keep_iterator(std::unordered_map<int, int>& m) {
  auto it = m.find(1);
  m[7] = 2;
  return it == m.end() ? 0 : it->second;
}

// rules: STN-35, STN-62
// expect: not-stone: loans: changes 'm' while the range-for iterator borrows
int insert_while_iterating(std::unordered_map<int, int>& m) {
  int n = 0;
  for (const auto& [k, v] : m) {
    m[k + 1000] = v;
    ++n;
  }
  return n;
}

// The elements of a set are const: auto& is const int&.
// rules: STN-35
// expect: stone: assuming
int write_elements(std::unordered_set<int>& s) {
  int n = 0;
  for (auto& e : s) n += e;
  return n;
}

struct Key {
  int v;
  // rules: STN-4
  // expect: stone
  bool operator==(const Key& o) const { return v == o.v; }
};
int hashed = 0;
template <>
struct std::hash<Key> {
  // rules: STN-4
  // expect: not-stone: uses variable 'hashed' with static storage
  std::size_t operator()(const Key& k) const {
    ++hashed;
    return static_cast<std::size_t>(k.v);
  }
};

// rules: STN-4
// expect: not-stone: calls non-stone 'std::hash<Key>::operator()'
int own_hash(int x) {
  std::unordered_set<Key> s;
  s.insert(Key{x});
  return static_cast<int>(s.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"count_twice", [] { return count_twice(1) == 3 ? 0 : 1; }},
    {"word_total", [] { return word_total("a") == 1 ? 0 : 1; }},
    {"sum_multi", [] { return sum_multi(2) == 5 ? 0 : 1; }},
    {"equal_keys", [] { return equal_keys(4) == 2 ? 0 : 1; }},
    {"keep_reference", [] {
       std::unordered_map<int, int> m{{1, 9}};
       for (int i = 10; i < 200; ++i) m[i] = i;
       return keep_reference(m) == 9 ? 0 : 1;
     }},
    {"insert_while_iterating", [] {
       std::unordered_map<int, int> m;
       for (int i = 0; i < 50; ++i) m[i] = i;
       return insert_while_iterating(m) >= 0 ? 0 : 1;
     }})
#endif
