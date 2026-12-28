// STN-39: on a std iterator that is a pointer (std::array,
// std::string_view), std::next(it, n) is the step `it + n`, std::prev(it, n)
// is `it - n` and std::advance(it, n) is `it += n`, also as the function
// objects std::ranges::next, prev and advance ([iterator.operations],
// [range.iter.ops]): the same answer as the operator forms. The step
// itself is checked as `it + 1` is, so stepping from the end is rejected.
// STN-167: `it = std::next(it)` keeps an iterator one.
#include <array>
#include <iterator>
#include <string_view>

// rules: STN-39
// expect: stone: assuming
int second(const std::array<int, 4>& a) { return *std::next(a.begin()); }

// rules: STN-39
// expect: stone: assuming
int last(const std::array<int, 4>& a) { return *std::prev(a.end()); }

// rules: STN-39
// expect: stone: assuming
int advanced(const std::array<int, 4>& a) {
  auto it = a.begin();
  std::advance(it, 1);
  return *it;
}

// rules: STN-39
// expect: stone: assuming
int ranges_second(const std::array<int, 4>& a) { return *std::ranges::next(a.begin()); }

// rules: STN-39
// expect: stone: assuming
int ranges_last(const std::array<int, 4>& a) { return *std::ranges::prev(a.end()); }

// rules: STN-39
// expect: stone: assuming
int ranges_advanced(const std::array<int, 4>& a) {
  auto it = a.begin();
  std::ranges::advance(it, 1);
  return *it;
}

// rules: STN-191
// expect: stone: assuming
int ranges_second_of_c_array(const int (&a)[4]) { return *std::ranges::next(std::begin(a)); }

// rules: STN-39, STN-89
// expect: stone: assuming
char last_of_view(std::string_view s) {
  if (s.empty()) return 0;
  return *std::prev(s.end());
}

// rules: STN-39, STN-167
// expect: stone: assuming
int sum_of_view(std::string_view s) {
  int n = 0;
  for (auto it = s.begin(); it != s.end(); it = std::next(it)) n += *it;
  return n;
}

// --- Still rejected ---

// rules: STN-39, STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
bool next_of_end(const std::array<int, 4>& a) {
  auto it = std::next(a.end());
  return it == a.end();
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'it', which may be null or one past the end
bool advance_from_end(const std::array<int, 4>& a) {
  auto it = a.end();
  std::advance(it, 1);
  return it == a.end();
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
int before_the_start(const std::array<int, 4>& a) { return *std::prev(a.end(), 5); }

// rules: STN-39, STN-89
// expect: not-stone: loans: steps a pointer, which may be null or one past the end
char last_of_untested_view(std::string_view s) { return *std::prev(s.end()); }
