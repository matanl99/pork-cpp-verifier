// pork-args: --silver
//
// SLV-119: a proof within --vector-bound (16) is repeated with twice the
// bound. Errors that need a few more elements than the bound take the
// verdict back; errors further up are not found.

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

// rules: SLV-119
// expect: stone: not silver: division by zero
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

// Within both bounds: silver.
// rules: SLV-119
// expect: silver: assuming std::vector size <= 16
int fits(const std::vector<int>& in) {
  int slots[40] = {};
  for (std::size_t k = 0; k < in.size(); ++k) slots[k] = in[k];
  return slots[0];
}

// Above the second bound (32): not found, and the verdict says which
// inputs it covers.
// rules: SLV-119
// expect: silver: assuming std::vector size <= 16
int far_above(const std::vector<int>& in) {
  const int left = 40 - static_cast<int>(in.size());
  return 600 / left;
}
