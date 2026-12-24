// STN-191: a pointer into an owned array is allowed in the forms where
// Stone can see that it stays inside the array (N from its type): a
// constant position read through, one range of the array given to a std
// function, and the loop from the start to the end that only reads
// through the pointer. Any other pointer into an array is rejected as
// before (STN-39), with a hint naming the forms.
// std-trust: builtin
#include <algorithm>
#include <iterator>

struct Gauge {
  int level = 0;
};
struct Meter : Gauge {
  int peak = 0;
};

struct Shelf {
  int slots[3] = {};
  // rules: STN-191
  // expect: stone
  int filled() const {
    int n = 0;
    for (const int* s = slots; s != slots + 3; ++s) n += *s;
    return n;
  }
};

// rules: STN-191
// expect: stone
int third_reading() {
  int r[4] = {5, 6, 7, 8};
  return *(r + 2);
}

// rules: STN-191
// expect: stone: assuming std::begin
int last_level() {
  const Gauge g[2] = {{1}, {3}};
  return (std::begin(g) + 1)->level;
}

// rules: STN-191
// expect: stone
int corner(const int (&grid)[2][3]) { return *(grid[1] + 2); }

// rules: STN-191
// expect: stone: assuming std::sort
int lowest_after_sort() {
  int r[4] = {9, 4, 7, 1};
  std::sort(r, r + 4);
  return r[0];
}

// rules: STN-191
// expect: stone: assuming std::end, std::fill
void reset_middle(int (&r)[5]) { std::fill(r + 1, std::end(r) - 1, 0); }

// rules: STN-191
// expect: stone
int total(const int (&r)[4]) {
  int t = 0;
  for (const int* p = r; p != r + 4; ++p) t += *p;
  return t;
}

// rules: STN-191
// expect: stone: assuming std::cbegin, std::cend
int total_levels(const Gauge (&g)[3]) {
  int t = 0;
  for (const Gauge* p = std::cbegin(g); p != std::cend(g); p++) t += p->level;
  return t;
}

// rules: STN-191
// expect: stone
void raise_all(int (&r)[4]) {
  for (int* p = r; p != r + 4; ++p) *p += 1;
}

// Counter-cases: a position outside, not constant, or in another array.
// A large unsigned offset must not be interpreted as -1.
// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int oversized_offset(const int (&a)[6]) {
  return *(a + 1 + 18446744073709551615ULL);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int one_past() {
  int r[4] = {};
  return *(r + 4);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: - (into an array
int before_start() {
  int r[4] = {};
  return *(r - 1);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int any_reading(int k) {
  int r[4] = {};
  return *(r + k);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int any_row(int i) {
  int grid[3][4] = {};
  return *(grid[i] + 1);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
void sort_across() {
  int r[4] = {};
  int q[4] = {};
  std::sort(r, q + 4);
}

// rules: STN-191
// expect: not-stone: calls std::sort with a range of 'r' from element 3 to element 1: the end lies before the start
void sort_reversed() {
  int r[4] = {};
  std::sort(r + 3, r + 1);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
void sort_too_far() {
  int r[4] = {};
  std::sort(r, r + 5);
}

// An output position: Stone cannot see that the target has room.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
void copy_into_short() {
  int r[4] = {};
  int q[2] = {};
  std::copy(r, r + 4, q);
}

// Two pointers that are not a range: iter_swap reads through both, and the
// end is no element.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
void swap_with_end() {
  int r[4] = {};
  std::iter_swap(r, r + 4);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int loop_across() {
  int r[4] = {};
  int q[4] = {};
  int t = 0;
  for (int* p = r; p != q + 4; ++p) t += *p;
  return t;
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int loop_past() {
  int r[4] = {};
  int t = 0;
  for (int* p = r; p != r + 5; ++p) t += *p;
  return t;
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int loop_skips() {
  int r[4] = {};
  int t = 0;
  for (int* p = r; p != r + 4; ++p) {
    t += *p;
    ++p;
  }
  return t;
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int loop_by_two() {
  int r[4] = {};
  int t = 0;
  for (int* p = r; p != r + 4; p += 2) t += *p;
  return t;
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int loop_keeps() {
  int r[4] = {};
  const int* kept = nullptr;
  for (int* p = r; p != r + 4; ++p) kept = p;
  return kept != nullptr ? 1 : 0;
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: + (into an array
int loop_down() {
  int r[4] = {};
  int t = 0;
  for (int* p = r + 4; p != r; --p) t += *p;
  return t;
}

// A pointer to a base steps by the base's size ([expr.add]/6).
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int loop_as_base() {
  Meter m[3] = {};
  int t = 0;
  for (Gauge* p = m; p != m + 3; ++p) t += p->level;
  return t;
}

// A pointer kept in a variable is not one of the forms.
// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay (into an array
int kept_start() {
  int r[2] = {1, 2};
  int* p = r;
  return *p;
}

// One past the end is no element: std::end(a) passed to a function that
// reads through its parameter, or kept in a variable, is rejected.
// rules: STN-112
// expect: stone: requires non-null 'p'
int read_one(const int* p) { return *p; }

// rules: STN-191, STN-39
// expect: not-stone: the end position 'std::end(r)' may be one past the end
int reads_the_end() {
  int r[4] = {1, 2, 3, 4};
  return read_one(std::end(r));
}

// rules: STN-191, STN-39
// expect: not-stone: 'e' (the end position 'std::cend(r)') may be one past the end
int keeps_the_end() {
  const int r[4] = {1, 2, 3, 4};
  const int* e = std::cend(r);
  return *e;
}

// The last element, a step back from the end, may be read and passed.
// rules: STN-191
// expect: stone: assuming std::begin, std::end
int last_one() {
  const int r[4] = {1, 2, 3, 4};
  int last = *(std::end(r) - 1);
  int first = read_one(std::begin(r));
  return last + first - 1;
}

// Not an array: unchanged.
// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: +
int past_a_scalar() {
  int x = 0;
  return *(&x + 1);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"third_reading", [] { return third_reading() == 7 ? 0 : 1; }},
               {"last_one", [] { return last_one() == 4 ? 0 : 1; }},
               {"last_level", [] { return last_level() == 3 ? 0 : 1; }},
               {"corner", [] {
                  const int grid[2][3] = {{1, 2, 3}, {4, 5, 6}};
                  return corner(grid) == 6 ? 0 : 1;
                }},
               {"lowest_after_sort", [] { return lowest_after_sort() == 1 ? 0 : 1; }},
               {"reset_middle", [] {
                  int five[5] = {1, 2, 3, 4, 5};
                  reset_middle(five);
                  return five[0] == 1 && five[1] == 0 && five[3] == 0 && five[4] == 5 ? 0 : 1;
                }},
               {"total", [] {
                  const int four[4] = {1, 2, 3, 4};
                  return total(four) == 10 ? 0 : 1;
                }},
               {"total_levels", [] {
                  const Gauge g[3] = {{1}, {2}, {3}};
                  return total_levels(g) == 6 ? 0 : 1;
                }},
               {"raise_all", [] {
                  int four[4] = {1, 2, 3, 4};
                  raise_all(four);
                  return four[0] == 2 && four[3] == 5 ? 0 : 1;
                }},
               {"Shelf::filled", [] {
                  Shelf s;
                  s.slots[2] = 4;
                  return s.filled() == 4 ? 0 : 1;
                }})
#endif
