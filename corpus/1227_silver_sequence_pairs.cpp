// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-225: copy_if, copy_backward, move_backward and swap_ranges over a
// sequence's iterators, and their results.
#include <algorithm>
#include <cassert>
#include <deque>
#include <span>
#include <vector>

// rules: SLV-225
// expect: silver: assuming
int positives_first(const std::vector<int>& items) {
  std::vector<int> kept(items.size(), -1);
  auto stop = std::copy_if(items.begin(), items.end(), kept.begin(), [](int x) { return x > 0; });
  for (auto it = kept.begin(); it != stop; ++it) assert(*it > 0);
  return 0;
}

// rules: SLV-225
// expect: no_room_for_kept: stone: not silver (error): precondition of 'std::copy_if': destination has room
int no_room_for_kept(const std::vector<int>& items) {
  std::vector<int> kept(1);
  std::copy_if(items.begin(), items.end(), kept.begin(), [](int x) { return x != 0; });
  return kept[0];
}

// rules: SLV-225
// expect: silver: assuming
int shifted_to_back() {
  std::vector<int> src{4, 5, 6};
  std::vector<int> dst(5, 0);
  auto start = std::copy_backward(src.begin(), src.end(), dst.end());
  assert(dst[1] == 0 && dst[2] == 4 && dst[4] == 6);
  assert(*start == 4);
  return 0;
}

// rules: SLV-225
// expect: short_backward: stone: not silver (error): precondition of 'std::copy_backward': the destination holds [first, last) before d_last
int short_backward(const std::vector<int>& items) {
  std::vector<int> dst(2);
  std::copy_backward(items.begin(), items.end(), dst.end());
  return dst[0];
}

// rules: SLV-225
// expect: silver: assuming
int moved_from_deque() {
  std::deque<int> from{1, 2, 3};
  std::deque<int> into(3, 0);
  std::move_backward(from.begin(), from.end(), into.end());
  assert(into[0] == 1 && into[2] == 3);
  return 0;
}

// rules: SLV-225
// expect: silver: assuming
int span_copied_back(std::span<const int> s) {
  std::vector<int> dst(s.size());
  std::copy_backward(s.begin(), s.end(), dst.end());
  for (std::size_t i = 0; i < s.size(); ++i) assert(dst[i] == s[i]);
  return 0;
}

// rules: SLV-225
// expect: silver: assuming
int heads_swapped() {
  std::vector<int> a{1, 2, 3, 4};
  std::vector<int> b{5, 6, 7};
  auto after = std::swap_ranges(a.begin(), a.begin() + 2, b.begin() + 1);
  assert(a[0] == 6 && a[1] == 7 && b[0] == 5 && b[1] == 1 && b[2] == 2);
  assert(*(after - 1) == 2);
  return 0;
}

// rules: SLV-225
// expect: swapped_too_far: stone: not silver (error): precondition of 'std::vector::iterator::operator*': it != end()
int swapped_too_far() {
  std::vector<int> a{1, 2, 3, 4};
  std::vector<int> b{5, 6, 7};
  auto after = std::swap_ranges(a.begin(), a.begin() + 2, b.begin() + 1);
  return *after;
}

// rules: SLV-225
// expect: swap_into_short: stone: not silver (error): precondition of 'std::swap_ranges': first2 holds [first1, last1)
int swap_into_short(std::vector<int>& a, std::vector<int>& b) {
  std::swap_ranges(a.begin(), a.end(), b.begin());
  return 0;
}
