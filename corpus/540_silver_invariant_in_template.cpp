// pork-args: --silver
//
// SLV-19 in a class template: the invariant of each specialization is
// assumed and checked as in a plain struct. Nothing in the program calls
// pork_invariant, so the compiler alone would never instantiate it; pork
// does, in every specialization the program has.

#include <pork/annotations.hpp>

#include <cstdint>

// Whether p is 1, 10, 100, ... up to top. Called only by the invariant, so
// it is instantiated with it. q <= top / 10, not q * 10 <= top: the
// product could overflow.
// rules: SLV-19
// expect: silver
constexpr bool power_of_ten_upto(std::int32_t p, std::int32_t top) {
  for (std::int32_t q = 1; q <= top / 10; q *= 10)
    if (p == q) return true;
  return p == top;
}

template <std::int32_t Top>
struct Tally {
  std::int64_t count;
  std::int32_t step;
  // rules: SLV-19
  // expect: Tally<100>::pork_invariant: silver
  // expect: Tally<1000>::pork_invariant: silver
  PORK_INVARIANT(count >= 0 && count <= 1'000'000 && power_of_ten_upto(step, Top));
};

// Without the invariant count * step could overflow, and the division could
// be by zero.
// rules: SLV-19
// expect: scaled<100>: silver
// expect: scaled<1000>: silver
template <std::int32_t Top> std::int64_t scaled(const Tally<Top>& t) {
  return t.count * t.step * 1'000'000'000 + Top / t.step;
}

// The invariant is also a postcondition of a Tally<Top>& parameter.
// rules: SLV-19
// expect: bump<100>: silver
template <std::int32_t Top> void bump(Tally<Top>& t) {
  if (t.count < 1'000'000) t.count = t.count + 1;
}

// rules: SLV-19
// expect: coarser<100>: stone: not silver: invariant of 'Tally' on exit from 'coarser<100>'
template <std::int32_t Top> void coarser(Tally<Top>& t) {
  t.step = t.step * 10;  // past Top for t.step == Top
}

// A caller has to establish the invariant of what it passes.
// rules: SLV-19
// expect: silver
std::int64_t use_valid() {
  Tally<100> a{5, 10};
  bump(a);
  Tally<1000> b{7, 1000};
  return scaled(a) + scaled(b);
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'Tally' on entry to 'scaled<100>'
std::int64_t use_invalid() {
  Tally<100> a{5, 3};  // 3 is not a power of ten
  return scaled(a);
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'Tally' on exit from 'coarser<100>'
void use_coarser(Tally<100>& t) { coarser(t); }
