// pork-args: --silver
//
// SLV-134: a local iterator of a std::array<T, N> is a pointer that Stone
// lets step as an iterator (STN-39) and leaves its range to Silver. Silver
// translates it as an index into the array: forming a position checks that
// it is in [begin(), end()], `*it` and `it->m` that it is not end(), and a
// position passed to a function that it is not end(). == and != compare
// positions of the same array. Algorithms take [first, last) of one array.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>
#include <numeric>

#include <pork/annotations.hpp>

struct Cell {
  int load;
  int cap;
};

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
int nth_score(const std::array<int, 4>& scores, int k) {
  PORK_PRE(k >= 0 && k < 4);
  auto it = scores.begin();
  it += k;
  return *it % 1000;
}

// rules: SLV-134, STN-39
// expect: stone: not silver: precondition of 'std::array::iterator::operator*': it != end()
int nth_score_or_end(const std::array<int, 4>& scores, int k) {
  PORK_PRE(k >= 0 && k <= 4);
  auto it = scores.begin() + k;
  return *it % 1000;
}

// rules: SLV-134, STN-39
// expect: stone: not silver: precondition of 'std::array::iterator::operator+=': the result is in [begin(), end()]
int skip_ahead(const std::array<int, 3>& row, unsigned long n) {
  auto it = row.begin();
  it += n;
  return *it % 1000;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
int back_from_middle(const std::array<int, 3>& row, int k) {
  PORK_PRE(k >= -2 && k <= 0);
  auto it = row.begin() + 2;
  it += k;
  return *it % 1000;
}

// rules: SLV-134, STN-39
// expect: stone: not silver: precondition of 'std::array::iterator::operator-=': the result is in [begin(), end()]
int step_back(const std::array<int, 3>& row, long long k) {
  auto it = row.begin();
  it -= k;
  return *it % 1000;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
int sum_up(const std::array<int, 4>& a) {
  int s = 0;
  for (auto it = a.begin(); it != a.end(); ++it) s += *it % 1000;
  return s;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
int sum_down(const std::array<int, 3>& a) {
  int s = 0;
  for (auto it = a.end(); it != a.begin();) {
    --it;
    s += *it % 1000;
  }
  return s;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
int position_of(const std::array<int, 3>& a, int x) {
  int at = 0;
  auto it = a.cbegin();
  while (it != a.cend() && *it != x) {
    ++it;
    ++at;
  }
  return it == a.cend() ? -1 : at;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
int spare_of_second(const std::array<Cell, 3>& cells) {
  auto it = cells.begin();
  ++it;
  return it->cap % 1000 - it->load % 1000;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array
void mark_ends(std::array<int, 5>& a) {
  auto it = a.begin();
  *it = 1;
  it = a.end() - 1;
  *it = 2;
}

// rules: SLV-134, STN-39
// expect: stone: not silver: precondition of 'std::array::iterator::operator*': it != end()
void mark_past(std::array<int, 3>& a) {
  auto it = a.begin();
  it += 3;
  *it = 1;
}

// rules: SLV-134, STN-39
// expect: silver: assuming std::array::begin, std::array::end, std::next
bool three_to_end(const std::array<int, 3>& a) { return std::next(a.begin(), 3) == a.end(); }

// With a constant count Stone sees the step out of the array (STN-39).
// rules: STN-39
// expect: not-stone: steps a std::array iterator to position 4 of an array of 3
bool four_to_end(const std::array<int, 3>& a) { return std::next(a.begin(), 4) == a.end(); }

// rules: SLV-134, STN-39
// expect: stone: not silver: precondition of 'std::next': the result is in [begin(), end()]
bool count_to_end(const std::array<int, 3>& a, int k) {
  if (k < 3 || k > 4) return false;
  return std::next(a.begin(), k) == a.end();
}

// rules: SLV-134, STN-112
// expect: silver: requires non-null 'p'
int read_one(const int* p) { return *p % 1000; }

// rules: SLV-134, STN-112
// expect: silver: assuming std::array
int read_at(const std::array<int, 4>& a, int k) {
  PORK_PRE(k >= 0 && k < 4);
  return read_one(a.begin() + k);
}

// rules: SLV-134, STN-112
// expect: stone: not silver: precondition of 'read_one': an iterator of a std::array passed to it is not end()
int read_at_or_end(const std::array<int, 4>& a, int k) {
  PORK_PRE(k >= 0 && k <= 4);
  return read_one(a.begin() + k);
}

// rules: SLV-134, SLV-131
// expect: silver: assuming std::array::begin, std::array::end, std::sort
void sort_tail(std::array<int, 4>& a) {
  auto first = a.begin() + 1;
  auto last = a.end();
  std::sort(first, last);
}

// A reversed range of known positions: Stone sees it.
// rules: SLV-134, SLV-131, STN-191
// expect: not-stone: calls std::accumulate with a range of 'a' from element 4 to element 0
int sum_reversed_range(const std::array<int, 4>& a) {
  return std::accumulate(a.cend(), a.cbegin(), 0) % 1000;
}

// A step Stone does not know: the reversed range is Silver's.
// rules: SLV-134, SLV-131
// expect: stone: not silver: precondition of 'std::accumulate': [first, last) is a valid range
int sum_reversed_at(const std::array<int, 4>& a, int k) {
  PORK_PRE(k == 3);
  return std::accumulate(a.cbegin() + k, a.cbegin() + 1, 0) % 1000;
}

// Positions of two arrays are not compared in the model.
// rules: SLV-134
// expect: stone: not silver: cannot translate to C: comparison of iterators into different std::arrays
bool same_start(const std::array<int, 3>& a, const std::array<int, 3>& b) { return a.begin() == b.begin(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"nth_score", [] { std::array<int, 4> s{1, 2, 3, 4}; return nth_score(s, 3) == 4 ? 0 : 1; }},
               {"back_from_middle", [] { std::array<int, 3> r{5, 6, 7}; return back_from_middle(r, -2) == 5 ? 0 : 1; }},
               {"sum_up", [] { std::array<int, 4> a{1, 2, 3, 4}; return sum_up(a) == 10 ? 0 : 1; }},
               {"sum_down", [] { std::array<int, 3> a{1, 2, 3}; return sum_down(a) == 6 ? 0 : 1; }},
               {"position_of", [] { std::array<int, 3> a{4, 5, 6}; return position_of(a, 6) == 2 && position_of(a, 9) == -1 ? 0 : 1; }},
               {"spare_of_second", [] { std::array<Cell, 3> c{{{1, 2}, {3, 7}, {0, 0}}}; return spare_of_second(c) == 4 ? 0 : 1; }},
               {"mark_ends", [] { std::array<int, 5> a{}; mark_ends(a); return a[0] == 1 && a[4] == 2 ? 0 : 1; }},
               {"three_to_end", [] { std::array<int, 3> a{4, 5, 6}; return three_to_end(a) ? 0 : 1; }},
               {"read_at", [] { std::array<int, 4> a{4, 5, 6, 7}; return read_at(a, 3) == 7 ? 0 : 1; }},
               {"sort_tail", [] { std::array<int, 4> a{9, 3, 2, 1}; sort_tail(a); return a[0] == 9 && a[1] == 1 && a[3] == 3 ? 0 : 1; }})
#endif
