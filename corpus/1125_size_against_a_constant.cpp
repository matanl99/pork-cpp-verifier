// A comparison of c.size() with a constant k >= 0 is a test of emptiness
// (STN-89): the branch on which the size is at least 1 makes c not empty.
// The other branch knows nothing.
// std-trust: builtin
#include <cstddef>
#include <span>
#include <string_view>

// rules: STN-89
// expect: stone: assuming
char below_two(std::string_view s) {
  if (s.size() < 2) return 0;
  return *s.data();
}

// rules: STN-89
// expect: stone: assuming
char at_most_one(std::string_view s) {
  if (s.size() <= 1) return 0;
  return *s.begin();
}

// rules: STN-89
// expect: stone: assuming
char above_two(std::string_view s) {
  if (s.size() > 2) return *s.data();
  return 0;
}

// rules: STN-89
// expect: stone: assuming
int at_least_three(std::span<const int> s) {
  if (s.size() >= 3) return *s.data();
  return 0;
}

// rules: STN-89
// expect: stone: assuming
char exactly_four(std::string_view s) {
  if (s.size() == 4) return *s.data();
  return 0;
}

// rules: STN-89
// expect: stone: assuming
char not_four(std::string_view s) {
  if (s.size() != 4) return 0;
  return *s.data();
}

// rules: STN-89
// expect: stone: assuming
char constant_first(std::string_view s) {
  if (2 > s.size()) return 0;
  return *s.data();
}

// --- Still rejected: the branch on which the size may be 0 ---

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char true_branch_of_below(std::string_view s) {
  if (s.size() < 2) return *s.data();
  return 0;
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char false_branch_of_four(std::string_view s) {
  if (s.size() == 4) return 0;
  return *s.data();
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char at_least_zero(std::string_view s) {
  if (s.size() >= 0) return *s.data();
  return 0;
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char below_zero_false(std::string_view s) {
  if (s.size() < 0) return 0;
  return *s.data();
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char against_a_variable(std::string_view s, std::size_t n) {
  if (s.size() < n) return 0;
  return *s.data();
}
