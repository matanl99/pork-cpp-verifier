// pork-args: --silver --no-warnings --vector-bound=6
// std-trust: builtin
// SLV-224: replace, remove, unique and rotate over a sequence's iterators,
// and std::move of a range.
#include <algorithm>
#include <cassert>
#include <deque>
#include <vector>

// rules: SLV-224
// expect: silver: assuming
int no_negatives(std::vector<int>& items) {
  std::replace_if(items.begin(), items.end(), [](int x) { return x < 0; }, 0);
  for (int x : items) assert(x >= 0);
  return 0;
}

// rules: SLV-224
// expect: replaced_outside: stone: not silver (error): assertion
int replaced_outside(std::vector<int>& items) {
  if (items.size() < 2) return 0;
  items[1] = 2;
  std::replace(items.begin(), items.begin() + 1, 2, 7);
  assert(items[1] == 7);
  return items[0];
}

// rules: SLV-224
// expect: silver: assuming
int ones_dropped(std::vector<int>& items) {
  if (items.size() != 3) return 0;
  items[0] = 1;
  items[1] = 2;
  items[2] = 1;
  std::remove(items.begin(), items.end(), 1);
  assert(items[0] == 2);
  return items[0];
}

// rules: SLV-224
// expect: silver: assuming
int runs_folded(std::vector<int>& items) {
  if (items.size() != 4) return 0;
  items[0] = 1;
  items[1] = 1;
  items[2] = 3;
  items[3] = 3;
  std::unique(items.begin(), items.end());
  assert(items[1] == 3);
  return items[0];
}

// rules: SLV-224
// expect: silver: assuming
int turned(std::vector<int>& items, int m) {
  if (items.size() != 3 || m < 0 || m > 3) return 0;
  items[0] = 1;
  items[1] = 2;
  items[2] = 3;
  std::rotate(items.begin(), items.begin() + m, items.end());
  assert(items[0] == (m == 3 ? 1 : m + 1));
  return items[0];
}

// rules: SLV-224
// expect: silver: assuming
int queue_cleaned(std::deque<int>& queue) {
  std::replace(queue.begin(), queue.end(), 2, 7);
  for (int x : queue) assert(x != 2);
  return 0;
}

// rules: SLV-224
// expect: moved_into_short: stone: not silver (error): precondition of 'std::move': the destination holds [first, last)
int moved_into_short(const std::vector<int>& items) {
  std::vector<int> out(2);
  std::move(items.begin(), items.end(), out.begin());
  return 0;
}
