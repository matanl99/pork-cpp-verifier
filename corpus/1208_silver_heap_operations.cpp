// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-206: the heap operations by their postconditions. The layout of a
// heap is left open: only what the standard says holds is proved.
#include <algorithm>
#include <array>
#include <cassert>
#include <functional>
#include <vector>

// rules: SLV-206
// expect: silver: assuming
bool heap_front_is_max() {
  std::vector<int> c{1, 4, 2, 3};
  std::make_heap(c.begin(), c.end());
  assert(c[0] == 4);
  return true;
}

// The rest of the layout is not fixed.
// rules: SLV-206
// expect: heap_layout: stone: not silver (error): assertion 'c[1] == 3'
bool heap_layout() {
  std::vector<int> c{1, 4, 2, 3};
  std::make_heap(c.begin(), c.end());
  assert(c[1] == 3);
  return true;
}

// rules: SLV-206
// expect: silver: assuming
bool pop_moves_max_back() {
  std::vector<int> c{1, 4, 2, 3};
  std::make_heap(c.begin(), c.end());
  std::pop_heap(c.begin(), c.end());
  assert(c[3] == 4 && c[0] == 3);
  return true;
}

// rules: SLV-206
// expect: silver: assuming
bool push_new_max() {
  std::vector<int> c{1, 4, 2, 3};
  std::make_heap(c.begin(), c.end());
  c.push_back(9);
  std::push_heap(c.begin(), c.end());
  assert(c[0] == 9);
  return true;
}

// rules: SLV-206
// expect: silver: assuming
bool sort_array_heap() {
  std::array<int, 4> c{1, 4, 2, 3};
  std::make_heap(c.begin(), c.end());
  std::sort_heap(c.begin(), c.end());
  assert(c[0] == 1 && c[1] == 2 && c[3] == 4);
  return true;
}

// rules: SLV-206, SLV-167
// expect: silver: assuming
bool min_heap() {
  std::vector<int> c{3, 4, 1, 2};
  std::make_heap(c.begin(), c.end(), std::greater<>{});
  assert(c[0] == 1);
  return std::is_heap(c.begin(), c.end(), std::greater<>{});
}

// rules: SLV-206
// expect: pop_not_a_heap: stone: not silver (error): precondition of 'std::pop_heap': [first, last) is a heap
bool pop_not_a_heap() {
  std::vector<int> c{1, 4, 2, 3};
  std::pop_heap(c.begin(), c.end());
  return true;
}

// rules: SLV-206
// expect: pop_any: stone: not silver (error): precondition of 'std::pop_heap': [first, last) is not empty
void pop_any(std::vector<int>& c) {
  std::pop_heap(c.begin(), c.end());
}

// rules: SLV-206
// expect: silver: assuming std::make_heap, std::pop_heap, std::vector size <= 16
void take_max(std::vector<int>& c) {
  if (c.empty()) return;
  std::make_heap(c.begin(), c.end());
  std::pop_heap(c.begin(), c.end());
  c.pop_back();
}
