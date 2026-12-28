// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-229, SLV-230: std::ranges::copy_if and std::ranges::copy_backward
// over a whole range or a pair of iterators.
#include <algorithm>
#include <cassert>
#include <deque>
#include <iterator>
#include <span>
#include <vector>

// rules: SLV-229
// expect: silver: assuming
int positives_only(const std::vector<int>& vals) {
  std::vector<int> picked(vals.size(), -1);
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 0; });
  for (int x : picked) assert(x != 0);
  return 0;
}

// rules: SLV-229
// expect: filler_left: stone: not silver (error): assertion
int filler_left(const std::vector<int>& vals) {
  std::vector<int> picked(vals.size(), -1);
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 0; });
  for (int x : picked) assert(x > 0);
  return 0;
}

// rules: SLV-229
// expect: one_slot: stone: not silver (error): precondition of 'std::ranges::copy_if': destination has room
int one_slot(const std::vector<int>& vals) {
  std::vector<int> picked(1);
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 0; });
  return picked[0];
}

// rules: SLV-229
// expect: silver: assuming
int picked_by_pair() {
  std::vector<int> vals{1, -2, 3};
  std::vector<int> picked(3, 9);
  std::ranges::copy_if(vals.begin(), vals.end(), picked.begin(), [](int x) { return x > 0; });
  assert(picked[0] == 1 && picked[1] == 3 && picked[2] == 9);
  return 0;
}

// rules: SLV-229
// expect: silver: assuming
int pushed_to_back() {
  std::vector<int> vals{4, 5};
  std::vector<int> slots(3, 0);
  std::ranges::copy_backward(vals, slots.end());
  assert(slots[0] == 0 && slots[1] == 4 && slots[2] == 5);
  return 0;
}

// rules: SLV-229
// expect: back_too_short: stone: not silver (error): precondition of 'std::ranges::copy_backward': the destination holds [first, last) before d_last
int back_too_short(const std::vector<int>& vals) {
  std::vector<int> slots(1);
  std::ranges::copy_backward(vals, slots.end());
  return slots[0];
}

// rules: SLV-229
// expect: silver: assuming
int deque_pair_back() {
  std::deque<int> vals{4, 5};
  std::deque<int> slots(2);
  std::ranges::copy_backward(vals.begin(), vals.end(), slots.end());
  assert(slots[0] == 4);
  return 0;
}

// rules: SLV-229
// expect: silver: assuming
int span_back(std::span<const int> view) {
  std::vector<int> slots(view.size());
  std::ranges::copy_backward(view, slots.end());
  for (std::size_t i = 0; i < view.size(); ++i) assert(slots[i] == view[i]);
  return 0;
}

// rules: SLV-229
// expect: negated: stone: not silver (not supported): cannot translate to C: std::ranges::copy_if with a projection (not translated yet)
int negated(const std::vector<int>& vals) {
  std::vector<int> picked(vals.size());
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 0; }, [](int x) { return -x; });
  return 0;
}

// SLV-230: from a deque or a span, into a deque, and through
// std::back_inserter.

// rules: SLV-230
// expect: silver: assuming
int from_deque() {
  std::deque<int> vals{1, 2};
  std::vector<int> picked(2);
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 1; });
  assert(picked[0] == 2);
  return 0;
}

// rules: SLV-230
// expect: silver: assuming
int classic_from_deque() {
  std::deque<int> vals{1, 2};
  std::vector<int> picked(2);
  std::copy_if(vals.begin(), vals.end(), picked.begin(), [](int x) { return x > 1; });
  assert(picked[0] == 2 && picked[1] == 0);
  return 0;
}

// rules: SLV-230
// expect: span_short: stone: not silver (error): precondition of 'std::ranges::copy_if': destination has room
int span_short(std::span<const int> view) {
  std::vector<int> picked(1);
  std::ranges::copy_if(view, picked.begin(), [](int x) { return x > 1; });
  return picked[0];
}

// rules: SLV-230
// expect: silver: assuming
int into_deque() {
  std::vector<int> vals{1, 2};
  std::deque<int> picked(2);
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 1; });
  assert(picked[0] == 2 && picked[1] == 0);
  return 0;
}

// rules: SLV-230
// expect: deque_short: stone: not silver (error): precondition of 'std::ranges::copy_if': destination has room
int deque_short() {
  std::vector<int> vals{2, 2};
  std::deque<int> picked(1);
  std::ranges::copy_if(vals, picked.begin(), [](int x) { return x > 1; });
  return picked[0];
}

// rules: SLV-229
// expect: silver: assuming
int span_pair_back(std::span<const int> view) {
  std::vector<int> slots(view.size());
  std::ranges::copy_backward(view.begin(), view.end(), slots.end());
  for (std::size_t i = 0; i < view.size(); ++i) assert(slots[i] == view[i]);
  return 0;
}

// rules: SLV-230
// expect: silver: assuming
int appended() {
  std::vector<int> vals{3, -1, 5};
  std::vector<int> picked{2};
  std::ranges::copy_if(vals, std::back_inserter(picked), [](int x) { return x > 0; });
  assert(picked.size() == 3 && picked[1] == 3 && picked[2] == 5);
  return 0;
}

// rules: SLV-230
// expect: appended_too_few: stone: not silver (error): assertion
int appended_too_few() {
  std::vector<int> vals{3, -1, 5};
  std::vector<int> picked;
  std::ranges::copy_if(vals.begin(), vals.end(), std::back_inserter(picked), [](int x) { return x > 0; });
  assert(picked.size() == 3);
  return 0;
}
