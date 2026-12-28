// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-226: the results of remove, remove_if, unique and rotate over a
// sequence's iterators.
#include <algorithm>
#include <cassert>
#include <deque>
#include <vector>

// rules: SLV-226
// expect: silver: assuming
int zeros_gone() {
  std::vector<int> nums{7, 0, 8, 0};
  auto kept_end = std::remove(nums.begin(), nums.end(), 0);
  assert(kept_end + 2 == nums.end());
  assert(nums[0] == 7 && *(kept_end - 1) == 8);
  return 0;
}

// rules: SLV-226
// expect: one_too_many: stone: not silver (error): assertion
int one_too_many() {
  std::vector<int> nums{7, 0, 8, 0};
  auto kept_end = std::remove(nums.begin(), nums.end(), 0);
  assert(kept_end + 1 == nums.end());
  return 0;
}

// rules: SLV-226
// expect: silver: assuming
int negatives_erased(std::vector<int>& nums) {
  auto kept_end = std::remove_if(nums.begin(), nums.end(), [](int x) { return x < 0; });
  nums.erase(kept_end, nums.end());
  for (int x : nums) assert(x >= 0);
  return 0;
}

// rules: SLV-226
// expect: read_at_new_end: stone: not silver (error): precondition of 'std::vector::iterator::operator*': it != end()
int read_at_new_end(std::vector<int>& nums) {
  auto kept_end = std::remove_if(nums.begin(), nums.end(), [](int x) { return x < 0; });
  return *kept_end;
}

// rules: SLV-226
// expect: silver: assuming
int runs_in_deque() {
  std::deque<int> nums{5, 5, 6, 6, 6, 9};
  auto kept_end = std::unique(nums.begin(), nums.end());
  assert(kept_end + 3 == nums.end());
  assert(*(kept_end - 1) == 9);
  return 0;
}

// rules: SLV-226
// expect: silver: assuming
int head_to_tail() {
  std::vector<int> nums{1, 2, 3, 4};
  auto old_first = std::rotate(nums.begin(), nums.begin() + 1, nums.end());
  assert(*old_first == 1 && old_first + 1 == nums.end());
  assert(nums[0] == 2);
  return 0;
}

// rules: SLV-226
// expect: wrong_old_first: stone: not silver (error): assertion
int wrong_old_first() {
  std::vector<int> nums{1, 2, 3, 4};
  auto old_first = std::rotate(nums.begin(), nums.begin() + 1, nums.end());
  assert(*old_first == 2);
  return 0;
}
