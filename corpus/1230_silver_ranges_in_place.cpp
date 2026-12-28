// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-228: std::ranges::replace, replace_if, remove, remove_if, unique and
// rotate over a whole range or a pair of iterators.
#include <algorithm>
#include <cassert>
#include <deque>
#include <vector>

// rules: SLV-228
// expect: silver: assuming
int no_zero_left(std::vector<int>& cells) {
  std::ranges::replace(cells, 0, 1);
  for (int x : cells) assert(x != 0);
  return 0;
}

// rules: SLV-228
// expect: no_one_left: stone: not silver (error): assertion
int no_one_left(std::vector<int>& cells) {
  std::ranges::replace(cells, 0, 1);
  for (int x : cells) assert(x != 1);
  return 0;
}

// rules: SLV-228
// expect: silver: assuming
int clamp_negatives(std::vector<int>& cells) {
  std::ranges::replace_if(cells, [](int x) { return x < 0; }, 0);
  for (int x : cells) assert(x >= 0);
  return 0;
}

// rules: SLV-228
// expect: silver: assuming
int zeros_moved_out() {
  std::vector<int> cells{6, 0, 7, 0};
  std::ranges::remove(cells, 0);
  assert(cells[0] == 6 && cells[1] == 7);
  return 0;
}

// rules: SLV-228
// expect: tail_unspecified: stone: not silver (error): assertion
int tail_unspecified() {
  std::vector<int> cells{6, 0, 7, 0};
  std::ranges::remove(cells, 0);
  assert(cells[3] == 0);
  return 0;
}

// rules: SLV-228
// expect: silver: assuming
int deque_negatives_moved() {
  std::deque<int> cells{-1, 4, -2, 5};
  std::ranges::remove_if(cells, [](int x) { return x < 0; });
  assert(cells[0] == 4 && cells[1] == 5);
  return 0;
}

// rules: SLV-228
// expect: silver: assuming
int runs_squeezed() {
  std::vector<int> cells{3, 3, 4, 4};
  std::ranges::unique(cells.begin(), cells.end());
  assert(cells[0] == 3 && cells[1] == 4);
  return 0;
}

// rules: SLV-228
// expect: silver: assuming
int left_by_one() {
  std::vector<int> cells{1, 2, 3, 4};
  std::ranges::rotate(cells, cells.begin() + 1);
  assert(cells[0] == 2 && cells[3] == 1);
  return 0;
}

// rules: SLV-228
// expect: not_left_by_one: stone: not silver (error): assertion
int not_left_by_one() {
  std::vector<int> cells{1, 2, 3, 4};
  std::ranges::rotate(cells.begin(), cells.begin() + 1, cells.end());
  assert(cells[0] == 1);
  return 0;
}

// rules: SLV-228
// expect: projected: stone: not silver (not supported): cannot translate to C: std::ranges::remove with a projection or comparator (not translated yet)
int projected(std::vector<int>& cells) {
  std::ranges::remove(cells, 0, [](int x) { return x / 2; });
  return 0;
}
