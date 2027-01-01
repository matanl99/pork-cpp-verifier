// DIA-2: a library call that the translation writes out as its own model
// (std::array's operator[], a std::string built from a literal, with the
// allocator it takes as a default argument) is part of the translated
// body, the same model the Silver proof used; it needs no body of its own.
// A library call translated as a contract (std::abs here) still does.
// pork-args: --diamond
// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <pork/annotations.hpp>

// rules: DIA-2
// expect: silver: assuming
std::uint32_t sum_plain(std::span<const std::uint32_t> v) {
  PORK_PRE(v.size() <= 4);
  std::uint32_t total = 0;
  for (std::size_t i = 0; i < v.size(); ++i) total += v[i];
  return total;
}

PORK_EQUIVALENT(sum_plain)
// rules: DIA-2
// expect: diamond: assuming
std::uint32_t sum_in_cell(std::span<const std::uint32_t> v) {
  PORK_PRE(v.size() <= 4);
  std::array<std::uint32_t, 1> cell{};
  for (std::size_t i = 0; i < v.size(); ++i) cell[0] += v[i];
  return cell[0];
}

// rules: DIA-2
// expect: silver: assuming
int count_plus_three(std::span<const int> v) {
  PORK_PRE(v.size() <= 2);
  return static_cast<int>(v.size()) + 3;
}

// The string model is bounded, so the comparison is Gold up to the bound.
PORK_EQUIVALENT(count_plus_three)
// rules: DIA-2
// expect: gold: assuming
int count_plus_word(std::span<const int> v) {
  PORK_PRE(v.size() <= 2);
  const std::string word = "abc";
  return static_cast<int>(v.size()) + static_cast<int>(word.size());
}

// rules: DIA-2
// expect: silver
int magnitude(int x) {
  PORK_PRE(x > -100 && x < 100);
  return x < 0 ? -x : x;
}

PORK_EQUIVALENT(magnitude)
// rules: DIA-2
// expect: stone: not silver (model limit): pork model limit: PORK_EQUIVALENT: missing executable body for c:@F@abs
int magnitude_by_abs(int x) {
  PORK_PRE(x > -100 && x < 100);
  return std::abs(x);
}
