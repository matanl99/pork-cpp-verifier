// STN-177: the call operator of a function object class is found as
// name lookup finds it: inherited from a base, brought in with a
// using-declaration, or a template (every instance). `!(b < a)` is a <= b.
// A comparator that is not rejected gets the assumption "strict weak order".
// std-trust: builtin
#include <algorithm>
#include <set>
#include <vector>

struct AtMost {
  // rules: STN-177
  // expect: stone
  bool operator()(int a, int b) const { return a <= b; }
};
struct AtMostChild : AtMost {};
struct AtMostShown : private AtMost {
  using AtMost::operator();
};
struct NotAbove {
  // rules: STN-177
  // expect: stone
  bool operator()(int a, int b) const { return !(b < a); }
};
struct Under {
  template <class V>
  // rules: STN-177
  // expect: stone
  bool operator()(const V& a, const V& b) const { return a < b; }
};

// rules: STN-177
// expect: not-stone: with the comparator 'AtMost::operator()' (a <= b)
void by_child(std::vector<int>& v) { std::sort(v.begin(), v.end(), AtMostChild{}); }

// rules: STN-177
// expect: not-stone: with the comparator 'AtMost::operator()' (a <= b)
void by_shown(std::vector<int>& v) { std::stable_sort(v.begin(), v.end(), AtMostShown{}); }

// rules: STN-177
// expect: not-stone: orders by 'AtMost::operator()' (a <= b)
bool child_set(int k) {
  std::set<int, AtMostChild> s;
  s.insert(k);
  return s.size() == 1;
}

// rules: STN-177
// expect: not-stone: (!(b < a), that is a <= b), which is not a strict weak ordering
void by_negation(std::vector<int>& v) { std::sort(v.begin(), v.end(), NotAbove{}); }

// rules: STN-177
// expect: stone: assuming
void by_template(std::vector<int>& v) { std::sort(v.begin(), v.end(), Under{}); }

struct Within {
  // rules: STN-177
  // expect: stone
  bool operator()(int a, int b) const { return a < b || a == b; }
};
struct Always {
  // rules: STN-177
  // expect: stone
  bool operator()(int, int) const { return true; }
};
struct Strict {
  // rules: STN-177
  // expect: stone
  bool operator()(int lhs, int rhs) const { return lhs < rhs; }
};
struct StrictChild : Strict {};

// rules: STN-177
// expect: not-stone: (an || with a == b), which is not a strict weak ordering
void by_within(std::vector<int>& v) { std::sort(v.begin(), v.end(), Within{}); }

// rules: STN-177
// expect: not-stone: (always true), which is not a strict weak ordering
void by_always(std::vector<int>& v) { std::sort(v.begin(), v.end(), Always{}); }

// rules: STN-177
// expect: not-stone: with the comparator 'AtMost::operator()' (a <= b)
void nth_by_child(std::vector<int>& v) { std::nth_element(v.begin(), v.begin(), v.end(), AtMostChild{}); }

// An inherited strict order keeps its assumption.
// rules: STN-177
// expect: stone: assuming
void by_strict_child(std::vector<int>& v) { std::sort(v.begin(), v.end(), StrictChild{}); }
