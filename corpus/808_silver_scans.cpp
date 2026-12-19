// pork-args: --silver
// std-trust: builtin
//
// SLV-175: std::inclusive_scan and std::exclusive_scan with std::plus. Every
// grouping of consecutive terms the standard allows is checked to fit; the
// outputs are then the sums from the left.

#include <array>
#include <cassert>
#include <climits>
#include <numeric>
#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-175
// expect: silver: std::inclusive_scan
int running_totals() {
  std::array<int, 4> steps{3, 1, 3, 2};
  std::array<int, 4> totals{};
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  assert(totals[0] == 3 && totals[1] == 4 && totals[2] == 7 && totals[3] == 9);
  return totals[3];
}

// rules: SLV-175
// expect: stone: not silver: assertion 'totals[3] != 9'
int running_totals_wrong() {
  std::array<int, 4> steps{3, 1, 3, 2};
  std::array<int, 4> totals{};
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  assert(totals[3] != 9);
  return totals[3];
}

// rules: SLV-175
// expect: silver: std::exclusive_scan
int offsets() {
  std::array<int, 4> sizes{3, 1, 3, 2};
  std::array<int, 4> starts{};
  std::exclusive_scan(sizes.begin(), sizes.end(), starts.begin(), 0);
  assert(starts[0] == 0 && starts[1] == 3 && starts[2] == 4 && starts[3] == 7);
  return starts[3];
}

// rules: SLV-175
// expect: stone: not silver: assertion 'starts[3] != 7'
int offsets_wrong() {
  std::array<int, 4> sizes{3, 1, 3, 2};
  std::array<int, 4> starts{};
  std::exclusive_scan(sizes.begin(), sizes.end(), starts.begin(), 0);
  assert(starts[3] != 7);
  return starts[3];
}

// The destination is one element short.
// rules: SLV-175
// expect: stone: not silver: precondition of 'std::inclusive_scan': the destination holds [first, last)
void short_destination(std::vector<int>& steps, std::vector<int>& totals) {
  if (steps.size() != 3 || totals.size() != 2) return;
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
}

// An empty range writes nothing, not even init.
// rules: SLV-175
// expect: silver: std::exclusive_scan
int nothing_written(std::vector<int>& steps, std::vector<int>& totals) {
  PORK_PRE(!totals.empty());
  steps.clear();
  totals[0] = -1;
  std::exclusive_scan(steps.begin(), steps.end(), totals.begin(), 5);
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  assert(totals[0] == -1);
  return totals[0];
}

// d_first may be first.
// rules: SLV-175
// expect: silver: std::exclusive_scan
int in_place(std::array<int, 3> counts) {
  counts = {2, 2, 2};
  std::exclusive_scan(counts.begin(), counts.end(), counts.begin(), 10);
  assert(counts[0] == 10 && counts[2] == 14);
  return counts[2];
}

// The result is the end of the written range.
// rules: SLV-175
// expect: silver: std::exclusive_scan
int end_returned() {
  std::array<int, 4> sizes{3, 1, 3, 2};
  std::array<int, 4> starts{};
  int* end = std::exclusive_scan(sizes.begin(), sizes.end(), starts.begin(), 0);
  assert(end == starts.end());
  return starts[3];
}

// Adding from the left fits, but INT_MAX + 1 is a grouping the standard
// allows for the last output.
// rules: SLV-175
// expect: stone: not silver: arithmetic overflow in 'std::inclusive_scan': a grouping of the terms the standard allows
int inner_grouping() {
  std::array<int, 4> steps{-5, INT_MAX, 1, -10};
  std::array<int, 4> totals{};
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  return totals[3];
}

// No consecutive terms overflow: INT_MAX + 1 would need a reordering.
// rules: SLV-175
// expect: silver: std::inclusive_scan
int every_grouping_fits() {
  std::array<int, 3> steps{INT_MAX, -1, 1};
  std::array<int, 3> totals{};
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  assert(totals[2] == INT_MAX);
  return totals[2];
}

// The last element is in no output of exclusive_scan.
// rules: SLV-175
// expect: silver: std::exclusive_scan
int last_left_out() {
  std::array<int, 2> sizes{1, INT_MAX};
  std::array<int, 2> starts{};
  std::exclusive_scan(sizes.begin(), sizes.end(), starts.begin(), 0);
  assert(starts[1] == 1);
  return starts[1];
}

// init is the first term.
// rules: SLV-175
// expect: stone: not silver: arithmetic overflow in 'std::exclusive_scan'
int init_overflows() {
  std::array<int, 2> sizes{1, 0};
  std::array<int, 2> starts{};
  std::exclusive_scan(sizes.begin(), sizes.end(), starts.begin(), INT_MAX);
  return starts[1];
}

// Unsigned sums wrap, the same for every grouping.
// rules: SLV-175
// expect: silver: std::inclusive_scan
unsigned wrapped() {
  std::array<unsigned, 2> steps{UINT_MAX, 2};
  std::array<unsigned, 2> totals{};
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  assert(totals[1] == 1);
  return totals[1];
}

// The destination one position into the input.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::inclusive_scan' may point into the same object
void shifted_onto_input(std::vector<int>& steps) {
  if (steps.size() < 2) return;
  std::inclusive_scan(steps.begin(), steps.end() - 1, steps.begin() + 1);
}

// Floating sums depend on the grouping.
// rules: SLV-175
// expect: stone: not silver: cannot translate to C: std::inclusive_scan over elements that are not integers of at least the rank of int
double floating(std::array<double, 2> steps) {
  std::array<double, 2> totals{};
  std::inclusive_scan(steps.begin(), steps.end(), totals.begin());
  return totals[1];
}
