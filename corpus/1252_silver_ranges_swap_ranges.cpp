// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-231: std::ranges::swap_ranges exchanges as many elements as the
// shorter range has.
#include <algorithm>
#include <cassert>
#include <deque>
#include <span>
#include <vector>

// rules: SLV-231
// expect: silver: assuming
int shorter_decides() {
  std::vector<int> ours{1, 2, 3};
  std::vector<int> theirs{7, 8};
  std::ranges::swap_ranges(ours, theirs);
  assert(ours[0] == 7 && ours[1] == 8 && ours[2] == 3);
  assert(theirs[0] == 1 && theirs[1] == 2);
  return 0;
}

// rules: SLV-231
// expect: third_untouched: stone: not silver (error): assertion
int third_untouched() {
  std::vector<int> ours{1, 2, 3};
  std::vector<int> theirs{7, 8};
  std::ranges::swap_ranges(ours, theirs);
  assert(ours[2] == 7);
  return 0;
}

// rules: SLV-231
// expect: silver: assuming
int any_sizes(std::vector<int>& ours, std::vector<int>& theirs) {
  std::ranges::swap_ranges(ours, theirs);
  return 0;
}

// rules: SLV-231
// expect: silver: assuming
int vector_with_deque() {
  std::vector<int> ours{1, 2, 3, 4};
  std::deque<int> theirs{9};
  std::ranges::swap_ranges(ours.begin() + 1, ours.end(), theirs.begin(), theirs.end());
  assert(ours[1] == 9 && ours[2] == 3 && theirs[0] == 2);
  return 0;
}

// rules: SLV-231
// expect: silver: assuming
int span_with_vector(std::span<int> view, std::vector<int>& theirs) {
  std::ranges::swap_ranges(view, theirs);
  return 0;
}
