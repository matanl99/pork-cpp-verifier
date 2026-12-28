// DIA-8 with --silver-via-equivalent: a replacement whose own Silver proof
// is bounded (its round reads sixteen elements) is Silver for every length
// when the pair is equal by induction over rounds, the reference is Silver
// for every length, the start is a constant expression (S0), and the rounds
// and the loop control are proved free of run-time errors on their own (S1,
// S2, L1, L2). Otherwise the function's own proof decides. The verdict line
// says `silver (via PORK_EQUIVALENT(ref))`; this test reads the assumptions,
// where the own proof's `std::span size <= 16` is gone.
// pork-args: --silver --silver-via-equivalent
// std-trust: builtin
#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

// rules: SLV-3
// expect: silver
unsigned lowest(unsigned a, unsigned x) { return x < a ? x : a; }

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned lowest_ref(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  for (unsigned x : v) acc = lowest(acc, x);
  return acc;
}

// rules: SLV-3
// expect: silver: assuming type std::span
unsigned lowest16(unsigned a, std::span<const unsigned, 16> p) {
  return lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(lowest(a, p[0]), p[1]), p[2]), p[3]), p[4]), p[5]), p[6]), p[7]), p[8]), p[9]), p[10]), p[11]), p[12]), p[13]), p[14]), p[15]);
}

// rules: DIA-8
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(lowest_ref) unsigned lowest_by16(std::span<const unsigned> v) {
  unsigned acc = 0xFFFFFFFFu;
  std::size_t k = 0;
  for (; k + 16 <= v.size(); k += 16) acc = lowest16(acc, v.subspan(k).first<16>());
  for (; k < v.size(); ++k) acc = lowest(acc, v[k]);
  return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned total(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc += x;
  return acc;
}

// The rounds inline.
// rules: DIA-8
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
PORK_EQUIVALENT(total) unsigned total_by16(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 16 <= v.size(); k += 16)
    acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3] + v[k + 4] + v[k + 5] + v[k + 6] + v[k + 7] + v[k + 8] + v[k + 9] + v[k + 10] + v[k + 11] + v[k + 12] + v[k + 13] + v[k + 14] + v[k + 15];
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned all_bits(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc &= x;
  return acc;
}

// acc is always 0 here, so the shift by acc is defined on every run, but
// the round alone shifts by any accumulator (S1): the own proof decides,
// and a note says so (the corpus test reads only notes with a help entry).
// rules: DIA-8
// expect: silver: assuming std::span size <= 16
PORK_EQUIVALENT(all_bits) unsigned all_bits_by16(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 16 <= v.size(); k += 16)
    acc = (acc & v[k] & v[k + 1] & v[k + 2] & v[k + 3] & v[k + 4] & v[k + 5] & v[k + 6] & v[k + 7] & v[k + 8] & v[k + 9] & v[k + 10] & v[k + 11] & v[k + 12] & v[k + 13] & v[k + 14] & v[k + 15]) + ((v[k] & 0u) << acc);
  for (; k < v.size(); ++k) acc &= v[k];
  return acc;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
unsigned from_top(std::span<const unsigned> v) {
  unsigned acc = 0x80000000u;
  for (unsigned x : v) acc += x;
  return acc;
}

// The start overflows; the comparison folds it to the same value (O1), but
// it is no constant expression (S0), and the own proof finds it.
// rules: DIA-8
// expect: stone: not silver: arithmetic overflow on signed + in 2147483647 + 1
PORK_EQUIVALENT(from_top) unsigned from_top_by16(std::span<const unsigned> v) {
  unsigned acc = 2147483647 + 1;
  std::size_t k = 0;
  for (; k + 16 <= v.size(); k += 16)
    acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3] + v[k + 4] + v[k + 5] + v[k + 6] + v[k + 7] + v[k + 8] + v[k + 9] + v[k + 10] + v[k + 11] + v[k + 12] + v[k + 13] + v[k + 14] + v[k + 15];
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}

// The first loop reads one past the end: outside the forms, so the own
// proof decides and finds the read.
// rules: DIA-8
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
PORK_EQUIVALENT(total) unsigned past_end_by16(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 16 <= v.size() + 1; k += 16)
    acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3] + v[k + 4] + v[k + 5] + v[k + 6] + v[k + 7] + v[k + 8] + v[k + 9] + v[k + 10] + v[k + 11] + v[k + 12] + v[k + 13] + v[k + 14] + v[k + 15];
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}
