// The end of a std::array<T, N> (STN-191, STN-89): `a.end()` and
// `a.cend()` are one past the end, no element. They may be a bound and be
// compared; read through, or passed to a function that reads through its
// parameter, they are rejected. A step back into the array (`a.end() - k`
// with a constant k <= N, `--it` on a local that holds the end) is an
// element again.

// std-trust: builtin
#include <algorithm>
#include <array>

// rules: STN-112
// expect: stone: requires non-null 'p'
int peek(const int* p) { return *p; }

// rules: STN-191, STN-112
// expect: not-stone: loans: passes the argument, which may be null or one past the end, to 'peek'
int peek_end(std::array<int, 4>& a) { return peek(a.end()); }

// rules: STN-191, STN-112
// expect: not-stone: loans: passes the argument, which may be null or one past the end, to 'peek'
int peek_cend(const std::array<int, 4>& a) { return peek(a.cend()); }

// rules: STN-191, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null or one past the end
int read_end(const std::array<int, 4>& a) { return *a.end(); }

// rules: STN-191, STN-89
// expect: not-stone: loans: dereferences 'stop', which may be null or one past the end
int read_kept_end(const std::array<int, 4>& a) {
  auto stop = a.end();
  return *stop;
}

// rules: STN-191, STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
int before_the_start(const std::array<int, 4>& a) { return *(a.end() - 5); }

// rules: STN-191
// expect: stone: assuming std::array
int last_two(const std::array<int, 4>& a) { return *(a.end() - 1) + peek(a.end() - 2); }

// rules: STN-191
// expect: stone: assuming std::array
int last_by_decrement(const std::array<int, 4>& a) {
  auto at = a.end();
  --at;
  return *at;
}

// rules: STN-191
// expect: stone: assuming std::array
int sum_backwards(const std::array<int, 4>& a) {
  int sum = 0;
  for (auto at = a.end(); at != a.begin();) {
    --at;
    sum += *at % 8;
  }
  return sum;
}

// rules: STN-191
// expect: stone: assuming std::array
int count_kept_bound(const std::array<int, 4>& a) {
  int n = 0;
  for (auto at = a.begin(), stop = a.end(); at != stop; ++at) n += *at > 0 ? 1 : 0;
  return n;
}

// rules: STN-191
// expect: stone: assuming std::array::end, std::fill
void clear_tail(std::array<int, 4>& a) { std::fill(a.end() - 2, a.end(), 0); }

// An empty array has no last element.
// rules: STN-191, STN-89
// expect: not-stone: loans: steps 'at', which may be null or one past the end
int last_of_none(const std::array<int, 0>& a) {
  auto at = a.end();
  --at;
  return *at;
}

// The end of another, empty array on one path: no last element there.
// rules: STN-191, STN-89
// expect: not-stone: loans: steps 'at', which may be null or one past the end
int last_of_either(const std::array<int, 4>& a, const std::array<int, 0>& none, bool pick) {
  auto at = a.end();
  if (pick) at = none.end();
  --at;
  return *at;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"last_two", [] { std::array<int, 4> a{1, 2, 3, 4}; return last_two(a) == 7 ? 0 : 1; }},
               {"last_by_decrement", [] { std::array<int, 4> a{1, 2, 3, 4}; return last_by_decrement(a) == 4 ? 0 : 1; }},
               {"sum_backwards", [] { std::array<int, 4> a{1, 2, 3, 9}; return sum_backwards(a) == 7 ? 0 : 1; }},
               {"count_kept_bound", [] { std::array<int, 4> a{1, -2, 3, 0}; return count_kept_bound(a) == 2 ? 0 : 1; }},
               {"clear_tail", [] { std::array<int, 4> a{1, 2, 3, 4}; clear_tail(a); return a[3] == 0 && a[1] == 2 ? 0 : 1; }})
#endif
