// The loans a parameter holds are one place in the model. When its type
// may borrow from more than one object, two positions there are not known
// to be in one object (STN-39).
// std-trust: builtin
#include <span>
#include <vector>

struct Range {
  std::vector<int>::const_iterator b, e;
};
struct TwoSpans {
  std::span<const int> a, b;
};

// rules: STN-39
// expect: not-stone: loans: compares 'what 'r' holds[*]' with 'what 'r' holds[*]', which are not known to be the same object
int sum(const Range& r) {
  int s = 0;
  for (auto it = r.b; it != r.e; ++it) s += *it;
  return s;
}

// rules: STN-39
// expect: not-stone: loans: compares 'what 't' holds[*]' with 'what 't' holds[*]', which are not known to be the same object
int same_end(const TwoSpans& t) { return t.a.begin() == t.b.end() ? 1 : 0; }

// rules: STN-39
// expect: not-stone: loans: subtracts 'what 't' holds[*]' from 'what 't' holds[*]', which are not known to be the same object
int distance(const TwoSpans& t) { return static_cast<int>(t.b.end() - t.a.begin()); }

// One view borrows from one object: its own begin and end are a range.
// rules: STN-39
// expect: stone: assuming
int count(const std::span<const int>& s) {
  int n = 0;
  for (auto it = s.begin(); it != s.end(); ++it) ++n;
  return n;
}

// rules: STN-39
// expect: stone: assuming
int first_of(const TwoSpans& t) { return t.a.empty() ? 0 : t.a[0]; }

// rules: STN-39
// expect: not-stone: loans: compares 'r[*]' with 'r[*]', which are not known to be the same object
int sum_copy(Range r) {
  int s = 0;
  for (auto it = r.b; it != r.e; ++it) s += *it;
  return s;
}

struct Pair {
  std::span<const int> a, b;
  // rules: STN-39
  // expect: not-stone: loans: compares 'what *this holds[*]' with 'what *this holds[*]', which are not known to be the same object
  bool same() const { return a.begin() == b.end(); }
};
