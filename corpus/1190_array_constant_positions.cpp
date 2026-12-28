// std-trust: builtin
// A constant position of a std::array iterator at or past the end, reached
// with +, -, std::next, std::prev or the std::ranges objects: a step out of
// [0, N] is undefined where it is written ([expr.add]/4), and a read at
// position N or beyond has no element ([array.overview]). Positions inside
// stay Stone; a position kept in a variable and stepped later is Silver's
// question (STN-39).
#include <array>
#include <iterator>

// --- Rejected ---

// rules: STN-191
// expect: not-stone: dereferences position 3 of a std::array of 3
int read_at_size() {
  std::array<int, 3> a{1, 2, 3};
  return *(a.begin() + 3);
}

// rules: STN-191
// expect: not-stone: dereferences position 3 of a std::array of 3
int read_next_at_size() {
  std::array<int, 3> a{1, 2, 3};
  return *std::next(a.begin(), 3);
}

// rules: STN-191
// expect: not-stone: dereferences position 4 of a std::array of 4
int read_ranges_next_at_size(const std::array<int, 4>& a) { return *std::ranges::next(a.begin(), 4); }

// rules: STN-191
// expect: not-stone: dereferences position 2 of a std::array of 2
int read_two_steps(const std::array<int, 2>& a) { return *std::next(std::next(a.cbegin())); }

// rules: STN-39
// expect: not-stone: steps a std::array iterator to position 5 of an array of 3
bool next_past_end() {
  std::array<int, 3> a{1, 2, 3};
  auto it = std::next(a.begin(), 5);
  return it == a.end();
}

// rules: STN-39
// expect: not-stone: steps a std::array iterator to position -1 of an array of 3
int prev_before_start() {
  std::array<int, 3> a{1, 2, 3};
  return *std::prev(a.end(), 4);
}

// rules: STN-191
// expect: not-stone: loans: dereferences 'it', which may be null or one past the end
int local_at_size() {
  std::array<int, 3> a{1, 2, 3};
  auto it = a.begin() + 3;
  return *it;
}

// --- Stone ---

// rules: STN-191
// expect: stone: assuming
int read_last() {
  std::array<int, 3> a{1, 2, 3};
  return *(a.begin() + 2) + *std::next(a.begin(), 2) + *std::prev(a.end(), 3);
}

// rules: STN-39
// expect: stone: assuming
bool next_to_end() {
  std::array<int, 3> a{1, 2, 3};
  return std::next(a.begin(), 3) == a.end();
}

// Stepping a variable is not bounded by Stone (STN-39).
// rules: STN-39
// expect: stone: assuming
bool advance_to_end() {
  std::array<int, 3> a{1, 2, 3};
  auto it = a.begin();
  std::advance(it, 3);
  return it == a.end();
}

// rules: STN-191
// expect: stone: assuming
int run_time_offset(int k) {
  std::array<int, 3> a{1, 2, 3};
  return k >= 0 && k < 3 ? *(a.begin() + k) : 0;
}
