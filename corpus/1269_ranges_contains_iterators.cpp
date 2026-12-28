// std-trust: builtin
#include <algorithm>
#include <vector>

// The iterator form reads [first, last) and gives a bool, as the range form
// does.
// rules: STN-77
// expect: stone: assuming
bool has_in_tail() {
  std::vector<int> levels{2, 5, 7};
  return std::ranges::contains(levels.begin() + 1, levels.end(), 5);
}

struct Sample {
  int level;
};

// With a projection.
// rules: STN-77
// expect: stone: assuming
bool has_level(const std::vector<Sample>& samples) {
  return std::ranges::contains(samples.begin(), samples.end(), 5, &Sample::level);
}

// The result is a bool: it borrows nothing from the local.
// rules: STN-77
// expect: stone: assuming
bool local_bool() {
  std::vector<int> levels{1};
  return std::ranges::contains(levels.begin(), levels.end(), 1);
}

// first and last must be in the same object.
// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::ranges::contains' is
bool across(const std::vector<int>& a, const std::vector<int>& b) {
  return std::ranges::contains(a.begin(), b.end(), 5);
}
