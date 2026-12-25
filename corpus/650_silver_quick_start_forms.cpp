// pork-args: --silver
// std-trust: builtin
//
// The integer forms in docs/quick_start.md, "Appendix: forms that work":
// Stone does not look at values, Silver does.

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-5
// expect: stone: not silver: arithmetic overflow on signed +
int add(int a, int b) { return a + b; }

// rules: SLV-5
// expect: silver
std::int64_t add_wide(int a, int b) { return static_cast<std::int64_t>(a) + b; }

// rules: SLV-5
// expect: silver: assuming
std::optional<int> add_checked(int a, int b) {
  if ((b > 0 && a > INT_MAX - b) || (b < 0 && a < INT_MIN - b)) return std::nullopt;
  return a + b;
}

// rules: SLV-5, SLV-17
// expect: silver
int add_small(int a, int b) {
  PORK_PRE(a >= 0 && a <= 1000 && b >= 0 && b <= 1000);
  PORK_POST(int, true);
  return a + b;
}

// rules: SLV-17
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int last(const std::vector<int>& v) { return v[v.size() - 1]; }

// rules: SLV-17
// expect: silver: assuming
int last_checked(const std::vector<int>& v) { return v.empty() ? 0 : v.back(); }

// esbmc unrolls the recursion and needs about 35 s, past the default 10 s.
// rules: SLV-16, SLV-17
// expect: silver
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
unsigned gcd(unsigned a, unsigned b) {
  PORK_PRE(a <= 1000 && b <= 1000);
  return b == 0 ? a : gcd(b, a % b);
}

// rules: SLV-5, SLV-17
// expect: silver
int fact(int n) {
  PORK_PRE(n >= 0 && n <= 12);
  PORK_POST(int r, r >= 1);
  return n <= 1 ? 1 : n * fact(n - 1);
}

// No bound on the depth: no answer within the time limit. With 64-bit
// arguments the recursion can run about 90 levels deep; with 32-bit ones a
// proof takes about 11 s, so close to the limit that the result would depend
// on the load.
// rules: SLV-16
// expect: stone: not silver
unsigned long long gcd_unbounded(unsigned long long a, unsigned long long b) {
  return b == 0 ? a : gcd_unbounded(b, a % b);
}

// The proof for every size takes close to the time limit: a faster
// machine finishes it (`size <= PTRDIFF_MAX / element size`), a slower one
// gives the proof up to the bound (`size <= 16`). Both are Silver under the
// precondition, which is what the case shows.
// rules: SLV-17
// expect: silver: assuming std::span size <=
void copy_into(std::span<const int> src, std::span<int> dst) {
  PORK_PRE(dst.size() >= src.size());
  for (std::size_t i = 0; i < src.size(); ++i) dst[i] = src[i];
}

// rules: SLV-17
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
void copy_into_unchecked(std::span<const int> src, std::span<int> dst) {
  for (std::size_t i = 0; i < src.size(); ++i) dst[i] = src[i];
}

// rules: SLV-17
// expect: silver: assuming
void copy_array(std::array<int, 8>& a, const std::array<int, 8>& b) { a = b; }

// rules: SLV-5
// expect: silver: assuming
std::uint32_t word_le(std::span<const std::uint8_t, 4> in) {
  return std::uint32_t{in[0]} | std::uint32_t{in[1]} << 8 | std::uint32_t{in[2]} << 16 | std::uint32_t{in[3]} << 24;
}

// rules: SLV-5
// expect: silver: assuming
std::uint32_t float_bits(float f) { return std::bit_cast<std::uint32_t>(f); }
