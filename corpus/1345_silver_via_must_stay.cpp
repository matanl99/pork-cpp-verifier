// DIA-8 with --silver-via-equivalent (on by default, so not named here):
// pairs whose results are equal (where defined) but whose replacement has
// a run-time error. The named form must not be given; the replacement's own
// proof decides and finds the error.
// pork-args: --silver
// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned total(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc += x;
  return acc;
}

// A shift by an element: 0u << v[k] is 0 where defined, so the results
// are equal, but v[k] >= 32 is undefined (S1 refuses the round).
// rules: DIA-8
// expect: stone: not silver: shift distance too large
// expect[esbmc]: stone: not silver: shift distance, operand or result out of range
PORK_EQUIVALENT(total) unsigned shifted_by4(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += (v[k] + v[k + 1] + v[k + 2] + v[k + 3]) + (0u << v[k]);
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// The start is no constant expression (S0): 1u << 32.
// rules: DIA-8
// expect: stone: not silver: shift distance too large
// expect[esbmc]: stone: not silver: shift distance, operand or result out of range
PORK_EQUIVALENT(total) unsigned wide_start_by4(std::span<const unsigned> v) {
  unsigned acc = 0u + (1u << 32);
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3];
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// The rest loop reads one past the end (k <= size): outside the forms,
// so the own proof decides and finds the read.
// rules: DIA-8
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
PORK_EQUIVALENT(total) unsigned tail_past_end_by4(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3];
  for (; k <= v.size(); ++k) acc += v[k];
  return acc;
}

// A round reads v[k + 4] with C = 4.
// rules: DIA-8
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
PORK_EQUIVALENT(total) unsigned round_past_end_by4(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3] + (v[k + 4] & 0u);
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// rules: SLV-3
// expect: stone: not silver: division by zero
unsigned divided(unsigned a, unsigned x) { return a / x; }

// rules: SLV-125
// expect: stone: not silver: division by zero
unsigned divided_ref(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  for (unsigned x : v) acc = divided(acc, x);
  return acc;
}

// A step that divides by an element: not Silver alone, so no induction.
// rules: DIA-8
// expect: stone: not silver: division by zero
PORK_EQUIVALENT(divided_ref) unsigned divided_by2(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  std::size_t k = 0;
  for (; k + 2 <= v.size(); k += 2) acc = divided(divided(acc, v[k]), v[k + 1]);
  for (; k < v.size(); ++k) acc = divided(acc, v[k]);
  return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned short short_product(std::span<const unsigned short> v) {
  unsigned short acc = 1;
  for (unsigned short x : v) acc = static_cast<unsigned short>(static_cast<unsigned>(acc) * x);
  return acc;
}

// unsigned short operands promote to int: acc * v[k] * v[k + 1] may
// overflow int (65535 * 65535), although the result modulo 2^16 is equal.
// rules: DIA-8
// expect: stone: not silver: arithmetic overflow on signed *
PORK_EQUIVALENT(short_product) unsigned short short_product_by2(std::span<const unsigned short> v) {
  unsigned short acc = 1;
  std::size_t k = 0;
  for (; k + 2 <= v.size(); k += 2) acc = static_cast<unsigned short>(acc * v[k] * v[k + 1]);
  for (; k < v.size(); ++k) acc = static_cast<unsigned short>(static_cast<unsigned>(acc) * v[k]);
  return acc;
}

// --- Control: the named form where the own proof is bounded ---

// rules: SLV-3
// expect: silver
std::uint32_t rotated(std::uint32_t a, std::uint32_t x) { return ((a << 5) | (a >> 27)) ^ x; }

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
std::uint32_t rotated_ref(std::span<const std::uint32_t> v) {
  std::uint32_t acc = 0x9E3779B9u;
  for (std::uint32_t x : v) acc = rotated(acc, x);
  return acc;
}

// Sixteen calls a round: the own proof holds up to 16 elements only
// ("silver (up to 16 elements): assuming std::span size <= 16"). The
// runner drops the parenthesis of a verdict, so the expectation pins the
// via form through its detail: only `silver (via PORK_EQUIVALENT(
// rotated_ref))` drops the own proof's bound and names the span's limit.
// rules: DIA-8
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(rotated_ref) std::uint32_t rotated_by16(std::span<const std::uint32_t> v) {
  std::uint32_t acc = 0x9E3779B9u;
  std::size_t k = 0;
  for (; k + 16 <= v.size(); k += 16)
    acc = rotated(rotated(rotated(rotated(rotated(rotated(rotated(rotated(rotated(rotated(rotated(rotated(rotated(
              rotated(rotated(rotated(acc, v[k]), v[k + 1]), v[k + 2]), v[k + 3]), v[k + 4]), v[k + 5]), v[k + 6]),
              v[k + 7]), v[k + 8]), v[k + 9]), v[k + 10]), v[k + 11]), v[k + 12]), v[k + 13]), v[k + 14]), v[k + 15]);
  for (; k < v.size(); ++k) acc = rotated(acc, v[k]);
  return acc;
}
