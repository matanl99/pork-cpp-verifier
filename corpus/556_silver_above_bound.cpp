// pork-args: --silver
//
// SLV-119: a proof within --vector-bound (16) is repeated with twice the
// bound. Errors that need a few more elements than the bound take the
// verdict back; errors further up are not found by it. A std::vector of
// integers used in place is also proved in model B, for every size
// (SLV-130), which finds them.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <string>
#include <vector>

// A fixed table of 18 slots, filled from the input.
// rules: SLV-119
// expect: stone: not silver: array index out of bounds
// expect[esbmc]: stone: not silver: array bounds violated
int fill_table(const std::vector<int>& in) {
  int slots[18] = {};
  for (std::size_t k = 0; k < in.size(); ++k) slots[k] = in[k];
  return slots[17];
}

// Model B finds the overflow of the int far up first.
// rules: SLV-119, SLV-130
// expect: stone: not silver: arithmetic overflow on signed -
int share(const std::vector<int>& in) {
  const int left = 19 - static_cast<int>(in.size());
  return 600 / left;
}

// rules: SLV-119
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int lookup(const std::string& word) {
  std::array<int, 24> codes{};
  return codes[word.size() + 6];
}

// Within both bounds, but not above 40 elements: model B finds it.
// rules: SLV-119, SLV-130
// expect: stone: not silver: array index out of bounds
// expect[esbmc]: stone: not silver: array bounds violated
int fits(const std::vector<int>& in) {
  int slots[40] = {};
  for (std::size_t k = 0; k < in.size(); ++k) slots[k] = in[k];
  return slots[0];
}

// Above the second bound (32): found only in model B.
// rules: SLV-119, SLV-130
// expect: stone: not silver: arithmetic overflow on signed -
int far_above(const std::vector<int>& in) {
  const int left = 40 - static_cast<int>(in.size());
  return 600 / left;
}
