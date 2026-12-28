// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-227: std::ranges::fill and std::ranges::reverse over a whole range
// or a pair of iterators.
#include <algorithm>
#include <array>
#include <cassert>
#include <deque>
#include <span>
#include <vector>

// rules: SLV-227
// expect: silver: assuming
int all_threes(std::vector<int>& slots) {
  std::ranges::fill(slots, 3);
  for (int x : slots) assert(x == 3);
  return 0;
}

// rules: SLV-227
// expect: first_kept: stone: not silver (error): assertion
int first_kept(std::vector<int>& slots) {
  if (slots.size() < 2) return 0;
  std::ranges::fill(slots.begin() + 1, slots.end(), 7);
  assert(slots[0] == 7);
  return 0;
}

// rules: SLV-227
// expect: silver: assuming
int deque_nines() {
  std::deque<long> slots(3);
  std::ranges::fill(slots, 9);
  assert(slots[2] == 9);
  return 0;
}

// rules: SLV-227
// expect: narrow_fill: stone: not silver (error): integer conversion out of range
int narrow_fill(std::vector<unsigned char>& bytes) {
  std::ranges::fill(bytes, 300);
  return 0;
}

// rules: SLV-227
// expect: silver: assuming
int array_tail() {
  std::array<int, 4> slots{};
  std::ranges::fill(slots.begin() + 1, slots.end(), 2);
  assert(slots[0] == 0 && slots[3] == 2);
  return 0;
}

// rules: SLV-227
// expect: silver: assuming
int span_ones(std::span<int> view) {
  int one = 1;
  std::ranges::fill(view, one);
  for (int x : view) assert(x == 1);
  return 0;
}

// rules: SLV-227
// expect: silver: assuming
int turned_around() {
  std::vector<int> seq{4, 5, 6};
  std::ranges::reverse(seq);
  assert(seq[0] == 6 && seq[2] == 4);
  return 0;
}

// rules: SLV-227
// expect: not_turned: stone: not silver (error): assertion
int not_turned() {
  std::array<int, 3> seq{4, 5, 6};
  std::ranges::reverse(seq);
  assert(seq[0] == 4);
  return 0;
}

// rules: SLV-227
// expect: silver: assuming
int c_array_turned() {
  int seq[4] = {1, 2, 3, 4};
  std::ranges::reverse(seq);
  assert(seq[0] == 4 && seq[3] == 1);
  return 0;
}

// rules: SLV-227
// expect: backwards_pair: stone: not silver (error): precondition of 'std::ranges::reverse': [first, last) is a valid range
int backwards_pair() {
  std::vector<int> seq{1, 2, 3};
  std::ranges::reverse(seq.end(), seq.begin());
  return 0;
}
