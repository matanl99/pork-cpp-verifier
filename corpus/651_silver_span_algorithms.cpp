// pork-args: --silver
// std-trust: builtin
//
// SLV-95 over a whole std::span (`s.begin(), s.end()` on one span), and
// std::copy into `d.begin()` of a std::span<T>: the same loops as over a
// std::vector, writing through the span's data into its source.
#include <algorithm>
#include <numeric>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

// rules: SLV-95, SLV-129
// expect: silver: std::span size <= 16
void copy_samples(std::span<const int> src, std::span<int> dst) {
  PORK_PRE(src.size() <= dst.size());
  std::copy(src.begin(), src.end(), dst.begin());
}

// rules: SLV-95, SLV-129
// expect: silver: std::span size <= 16
void copy_all(std::span<const int> src, std::span<int> dst) {
  PORK_PRE(src.size() <= dst.size());
  std::ranges::copy(src, dst.begin());
}

// rules: SLV-95
// expect: stone: not silver: precondition of 'std::copy': the destination holds [first, last)
void copy_unchecked(std::span<const int> src, std::span<int> dst) { std::copy(src.begin(), src.end(), dst.begin()); }

// The copy writes the source of dst.
// rules: SLV-95, SLV-129
// expect: stone: not silver: division by zero
int scale_first(const std::vector<int>& from, std::vector<int>& to) {
  PORK_PRE(from.size() == 1 && to.size() == 1 && from[0] == 0);
  copy_samples(from, to);
  return 100 / to[0];
}

// rules: SLV-95, SLV-129
// expect: silver: std::span size <= 16
void clear_all(std::span<int> s) { std::fill(s.begin(), s.end(), 0); }

// rules: SLV-95, SLV-129
// expect: silver: std::span size <= 16
void order(std::span<int> s) { std::sort(s.begin(), s.end()); }

// rules: SLV-95
// expect: stone: not silver: arithmetic overflow
int total(std::span<const int> s) { return std::accumulate(s.begin(), s.end(), 0); }

// An iterator into a span is followed no further.
// rules: SLV-95
// expect: stone: not silver (not supported yet): Silver does not handle type
long copied(std::span<const int> src, std::span<int> dst) {
  PORK_PRE(src.size() <= dst.size());
  auto end = std::copy(src.begin(), src.end(), dst.begin());
  return end - dst.begin();
}
