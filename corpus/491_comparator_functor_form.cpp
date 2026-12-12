// STN-177: a function object class of the program whose operator() is
// `return a <= b;` (>=, ==, != too) is not a strict weak order, like a lambda
// or a function with that body: rejected in Stone as an argument and as the
// comparison type of an ordered container.
// std-trust: builtin
#include <algorithm>
#include <map>
#include <set>
#include <vector>

struct NotAfter {
  // rules: STN-177
  // expect: stone
  bool operator()(int a, int b) const { return a <= b; }
};

struct Before {
  // rules: STN-177
  // expect: stone
  bool operator()(int lhs, int rhs) const { return lhs < rhs; }
};

// rules: STN-177
// expect: not-stone: with the comparator 'NotAfter::operator()' (a <= b), which is not a strict weak ordering
void order_loose(std::vector<int>& v) { std::sort(v.begin(), v.end(), NotAfter{}); }

// rules: STN-177
// expect: not-stone: orders by 'NotAfter::operator()' (a <= b), which is not a strict weak ordering
int distinct_loose(const std::vector<int>& v) {
  std::set<int, NotAfter> s(v.begin(), v.end());
  return static_cast<int>(s.size());
}

// rules: STN-177
// expect: not-stone: orders by 'NotAfter::operator()' (a <= b)
int tally_loose(const std::vector<int>& v) {
  std::map<int, int, NotAfter> counts;
  for (int x : v) counts[x] += 1;
  return static_cast<int>(counts.size());
}

// rules: STN-177
// expect: stone: assuming
void order_strict(std::vector<int>& v) { std::sort(v.begin(), v.end(), Before{}); }
