// pork-args: --silver
// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>

// [array.members]: fill(v) assigns v to every element.
// rules: STN-17, SLV-97
// expect: silver: assuming
void member_fill() {
  std::array<int, 4> levels;
  levels.fill(7);
  assert(levels[3] == 7);
}

// rules: STN-17, SLV-97
// expect: stone: not silver (error): assertion
void member_fill_wrong() {
  std::array<int, 4> levels;
  levels.fill(7);
  assert(levels[3] == 8);
}

using Pixel = std::array<unsigned char, 3>;

// Elements that are std::arrays of scalars.
// rules: STN-17, SLV-97
// expect: silver: assuming
void nested_fill() {
  std::array<Pixel, 5> row;
  row.fill({9, 0, 4});
  assert(row[4][0] == 9 && row[1][2] == 4);
}

// rules: STN-17, SLV-97
// expect: silver: assuming
void algorithm_fill() {
  std::array<double, 3> weights;
  std::fill(weights.begin(), weights.end(), 0.5);
  assert(weights[0] + weights[2] == 1.0);
}

// rules: STN-17, SLV-97
// expect: silver: assuming
void ranges_fill() {
  std::array<int, 3> counts;
  std::ranges::fill(counts, 2);
  assert(counts[1] == 2);
}

// A read before the fill.
// rules: STN-17
// expect: not-stone: local variable 'levels' is not initialized: the function reads 'levels' before writing it
int read_first() {
  std::array<int, 4> levels;
  int first = levels[0];
  levels.fill(1);
  return first + levels[1];
}

// The fill reads the array it fills.
// rules: STN-17
// expect: not-stone: local variable 'levels' is not initialized: the function reads 'levels' before writing it
int fill_from_itself() {
  std::array<int, 4> levels;
  levels.fill(levels[2]);
  return levels[1];
}

// Only part of it.
// rules: STN-17
// expect: not-stone: local variable 'levels' is not initialized: the function reads 'levels' before writing it
int partial_fill() {
  std::array<int, 4> levels;
  std::fill(levels.begin(), levels.begin() + 2, 5);
  return levels[3];
}

// Not on every path.
// rules: STN-17
// expect: not-stone: local variable 'levels' is not initialized: the function reads 'levels' before writing it
int fill_if(bool ready) {
  std::array<int, 4> levels;
  if (ready) levels.fill(3);
  return levels[0];
}

// An element write is no fill.
// rules: STN-17
// expect: not-stone: local variable 'levels' is not initialized: the function reads 'levels' before writing it
int element_write() {
  std::array<int, 2> levels;
  levels[0] = 1;
  return levels[0];
}

// Pointers are no scalars here.
// rules: STN-17
// expect: not-stone: local variable 'slots' is not initialized
int pointers() {
  int x = 1;
  std::array<int*, 2> slots;
  slots.fill(&x);
  return *slots[0];
}
