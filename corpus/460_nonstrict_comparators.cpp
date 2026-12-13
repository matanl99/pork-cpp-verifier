// STN-177: an own comparator whose body is only `a <= b` (or >=, ==, !=), also
// on the same member of both sides, is never irreflexive: comp(x, x) holds, so
// a sorting algorithm or ordered container given it is undefined
// ([alg.sorting]/3). A comparator of any other form is not judged here.
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <queue>
#include <set>
#include <vector>

struct Reading {
  int level;
  int stamp;
};

// As a function of its own it is fine; what it is given to decides.
// rules: STN-177
// expect: stone
inline bool at_most(int x, int y) { return x <= y; }

// rules: STN-177
// expect: stone
inline bool before(int x, int y) { return x < y; }

// rules: STN-177
// expect: not-stone: calls std::sort with the comparator a lambda (a <= b), which is not a strict weak ordering
void sort_lambda(std::vector<int>& xs) {
  std::sort(xs.begin(), xs.end(), [](int p, int q) { return p <= q; });
}

// rules: STN-177
// expect: not-stone: calls std::stable_sort with the comparator 'at_most' (a <= b)
void sort_function(std::vector<int>& xs) { std::stable_sort(xs.begin(), xs.end(), at_most); }

// rules: STN-177
// expect: not-stone: calls std::sort with the comparator 'at_most' (a <= b)
void sort_address(std::vector<int>& xs) { std::sort(xs.begin(), xs.end(), &at_most); }

// The operands in the other order: `q >= p` with the parameters (p, q) is
// a <= b, and the reason says so.
// rules: STN-177
// expect: not-stone: calls std::sort with the comparator a lambda (a <= b), which is not a strict weak ordering
void sort_mirrored(std::vector<int>& xs) {
  std::sort(xs.begin(), xs.end(), [](int p, int q) { return q >= p; });
}
// rules: STN-177
// expect: not-stone: calls std::sort with the comparator a lambda (a >= b)
void sort_mirrored_member(std::vector<Reading>& rs) {
  std::sort(rs.begin(), rs.end(), [](const Reading& p, const Reading& q) { return q.stamp <= p.stamp; });
}

struct Slot {
  int at;
  // rules: STN-177
  // expect: stone
  bool operator<(const Slot& o) const { return o.at >= at; }
};
// rules: STN-177
// expect: not-stone: calls std::sort, which compares by 'Slot::operator<' (a <= b), which is not a strict weak ordering
void sort_slots(std::vector<Slot>& ss) { std::sort(ss.begin(), ss.end()); }

// The same member on both sides.
// rules: STN-177
// expect: not-stone: calls std::sort with the comparator a lambda (a >= b)
void sort_member(std::vector<Reading>& rs) {
  std::sort(rs.begin(), rs.end(), [](const Reading& p, const Reading& q) { return p.level >= q.level; });
}

// A generic lambda, checked in the form the call uses.
// rules: STN-177
// expect: not-stone: with the comparator a lambda (a == b)
int lowest(const std::vector<int>& xs) {
  auto it = std::min_element(xs.begin(), xs.end(), [](auto p, auto q) { return p == q; });
  return it == xs.end() ? 0 : *it;
}

// rules: STN-177
// expect: not-stone: with the comparator a lambda (a <= b)
void ranges_lambda(std::vector<int>& xs) {
  std::ranges::sort(xs, [](int p, int q) { return p <= q; });
}

// An ordered container keyed by the lambda's type.
// rules: STN-177
// expect: not-stone: which is not a strict weak ordering
std::size_t distinct(const std::vector<int>& xs) {
  auto cmp = [](int p, int q) { return p <= q; };
  std::set<int, decltype(cmp)> seen(cmp);
  for (const int x : xs) seen.insert(x);
  return seen.size();
}

// rules: STN-177
// expect: stone: assuming
void sort_strict(std::vector<int>& xs) {
  std::sort(xs.begin(), xs.end(), [](int p, int q) { return p < q; });
}

// rules: STN-177
// expect: stone: assuming
void sort_strict_function(std::vector<int>& xs) { std::sort(xs.begin(), xs.end(), before); }

// Two fields, lexicographic: strict.
// rules: STN-177
// expect: stone: assuming
void sort_two_fields(std::vector<Reading>& rs) {
  std::sort(rs.begin(), rs.end(), [](const Reading& p, const Reading& q) {
    return p.level < q.level || (p.level == q.level && p.stamp < q.stamp);
  });
}

// Equality where the algorithm asks for it is right.
// rules: STN-177
// expect: stone: assuming
bool same(const std::vector<int>& xs, const std::vector<int>& ys) {
  return std::equal(xs.begin(), xs.end(), ys.begin(), ys.end(), [](int p, int q) { return p == q; });
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"sort_strict", [] {
       std::vector<int> xs{3, 1, 2};
       sort_strict(xs);
       return xs == std::vector<int>{1, 2, 3} ? 0 : 1;
     }},
    {"sort_two_fields", [] {
       std::vector<Reading> rs{{2, 1}, {1, 5}, {2, 0}};
       sort_two_fields(rs);
       return rs[0].level == 1 && rs[1].stamp == 0 && rs[2].stamp == 1 ? 0 : 1;
     }},
    {"same", [] { return same({1, 2}, {1, 2}) ? 0 : 1; }});
#endif
