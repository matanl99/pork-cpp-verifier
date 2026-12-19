// pork-args: --silver
// std-trust: builtin
//
// SLV-130, SLV-157: a std algorithm over positions in a std::array runs to
// the array's true size, also when it is larger than the model's capacity
// for vectors. Each case sets the last of 64 elements, runs the algorithm
// and checks the last element (or the sum): the wrong assertion is found, the
// right one is proved.

#include <algorithm>
#include <array>
#include <cassert>
#include <execution>
#include <numeric>

using Row = std::array<int, 64>;

// rules: SLV-157
// expect: stone: not silver: assertion 'row[63] == 0'
void each_stale(Row& row) {
  row[63] = 0;
  std::for_each(row.begin(), row.end(), [](int& x) { x = 7; });
  assert(row[63] == 0);
}

// rules: SLV-157
// expect: silver: std::array::begin
void each_written(Row& row) {
  row[63] = 0;
  std::for_each(row.begin(), row.end(), [](int& x) { x = 7; });
  assert(row[63] == 7);
}

// rules: SLV-157
// expect: stone: not silver: assertion 'row[63] == 0'
void par_stale(Row& row) {
  row[63] = 0;
  std::for_each(std::execution::par, row.begin(), row.end(), [](int& x) { x = 7; });
  assert(row[63] == 0);
}

// rules: SLV-157
// expect: silver: std::array::begin
void par_written(Row& row) {
  row[63] = 0;
  std::for_each(std::execution::par, row.begin(), row.end(), [](int& x) { x = 7; });
  assert(row[63] == 7);
}

// rules: SLV-130
// expect: stone: not silver: assertion 'row[63] == 0'
void fill_stale(Row& row) {
  row[63] = 0;
  std::fill(row.begin(), row.end(), 7);
  assert(row[63] == 0);
}

// rules: SLV-130
// expect: silver: std::array::begin
void fill_written(Row& row) {
  row[63] = 0;
  std::fill(row.begin(), row.end(), 7);
  assert(row[63] == 7);
}

// rules: SLV-130
// expect: stone: not silver: assertion 'total == 0'
void sum_missing(Row& row) {
  row.fill(0);
  row[63] = 7;
  int total = std::accumulate(row.begin(), row.end(), 0);
  assert(total == 0);
}

// rules: SLV-130
// expect: silver: std::array::begin
void sum_counted(Row& row) {
  row.fill(0);
  row[63] = 7;
  int total = std::accumulate(row.begin(), row.end(), 0);
  assert(total == 7);
}
