// SLV-81: a for loop over constants whose body only reads its counter keeps
// its count K as the counter's limit. `return i;` reads i: in C++23 it moves
// i implicitly, which is still a read. A search that returns its counter is
// unrolled in a caller's proof (SLV-127), with K rounds instead of --unwind.
// pork-args: --silver
#include <array>
#include <cstddef>

constexpr std::size_t slots = 100;
using Table = std::array<unsigned, slots>;

// rules: SLV-81, SLV-127
// expect: silver: assuming std::array
std::size_t find_slot(const Table& t, unsigned key) {
  for (std::size_t i = 0; i < slots; ++i) {
    if (t[i] == key) return i;
  }
  return slots;
}

// rules: SLV-81
// expect: silver: assuming loop at line 15: 100 iterations, std::array
unsigned value_at(const Table& t, unsigned key) {
  const std::size_t i = find_slot(t, key);
  return i == slots ? 0u : t[i];
}

// The counter is written in the body: the count is not known, and the loop
// keeps --unwind (it may still need all 100 rounds).
// rules: SLV-81
// expect: stone: not silver (model limit): loop may need more than 64 iterations (raise --unwind) at 704_silver_return_counter_bound.cpp:33
std::size_t find_skipping_slot(const Table& t, unsigned key) {
  for (std::size_t i = 0; i < slots; ++i) {
    if (t[i] == key) return i;
    if (t[i] == 0) ++i;
  }
  return slots;
}

