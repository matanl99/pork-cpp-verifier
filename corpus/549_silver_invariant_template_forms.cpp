// pork-args: --silver
//
// SLV-19 in more class template forms: a class template nested in another,
// an explicit specialization with its own invariant (written in the
// specialization, not instantiated from the primary template), and a
// specialization that is only named in sizeof (sizeof completes it, so its
// invariant is checked like any other).

#include <pork/annotations.hpp>

#include <cstdint>

// rules: SLV-19
// expect: silver
constexpr bool small_count(std::int32_t c, std::int32_t limit) { return c >= 0 && c <= limit; }

template <std::int32_t Limit>
struct Outer {
  template <std::int32_t Step>
  struct Inner {
    std::int32_t count;
    // rules: SLV-19
    // expect: Outer<50>::Inner<2>::pork_invariant: silver
    PORK_INVARIANT(small_count(count, Limit));
  };
};

// count * Step + 1 overflows without the invariant.
// rules: SLV-19
// expect: silver
std::int32_t nested(const Outer<50>::Inner<2>& in) { return in.count * 2'000'000 * 21 + 1; }

template <std::int32_t N>
struct Box {
  std::int32_t v;
  // rules: SLV-19
  // expect: Box<1>::pork_invariant: silver
  // expect: Box<7>::pork_invariant: silver
  PORK_INVARIANT(v >= 0 && v <= N);
};

// The explicit specialization's own invariant: v is never 0.
template <>
struct Box<0> {
  std::int32_t v;
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(v >= 1 && v <= 1000);
};

// rules: SLV-19
// expect: silver
std::int32_t primary(const Box<1>& b) { return 100 / (b.v + 1); }

// rules: SLV-19
// expect: silver
std::int32_t special(const Box<0>& b) { return 100 / b.v; }

// rules: SLV-19
// expect: stone: not silver: invariant of 'Box' on exit from 'zero'
void zero(Box<0>& b) { b.v = 0; }

// Box<7> is only named in sizeof: complete, but nothing reads one.
// rules: SLV-19
// expect: silver
unsigned long size_only() { return sizeof(Box<7>); }
