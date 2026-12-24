// pork-args: --silver
//
// SLV-125, SLV-156: a counted for loop whose round is statements gets as
// its invariant the preconditions of the steps the round calls with the
// state it writes (free functions with a contract whose precondition reads
// only variables outside the round). The invariant is assumed where a round
// starts by a jump and checked when a round goes on to the next. Without
// such a step the invariant is true.

// std-trust: builtin
#include <cstddef>
#include <pork/annotations.hpp>
#include <span>

namespace round_invariant {

struct Count {
  std::size_t n;
};

// rules: SLV-67
// expect: silver
void bump(Count& c, std::size_t k) {
  PORK_PRE(c.n <= k && k < 1000);
  PORK_POST(void, c.n <= k + 1);
  c.n += 1;
}

// c.n <= k at every round, so the division after the loop is safe for
// every size.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
std::size_t divide_rest(std::span<const int> v) {
  PORK_PRE(v.size() <= 1000);
  Count c{0};
  for (std::size_t k = 0; k < v.size(); ++k) {
    if (v[k] > 0) bump(c, k);
  }
  return 100 / (1001 - c.n);
}

// The round moves the state past the invariant.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'round_invariant::bump'
std::size_t twice(std::span<const int> v) {
  PORK_PRE(v.size() <= 1000);
  Count c{0};
  for (std::size_t k = 0; k < v.size(); ++k) {
    if (v[k] > 0) bump(c, k);
    c.n += 1;
  }
  return c.n;
}

// No step: the invariant is true, the proof by induction fails and the
// loop is unrolled.
// rules: SLV-125
// expect: silver: assuming std::span size <= 16
std::size_t divide_plain(std::span<const int> v) {
  PORK_PRE(v.size() <= 1000);
  std::size_t n = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    if (v[k] > 0) n += 1;
  }
  return 100 / (1001 - n);
}

}  // namespace round_invariant
