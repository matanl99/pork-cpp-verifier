// Family 8: && and || with a call on the right that has a side effect: the
// right operand runs only when the left does not decide ([expr.log.and],
// [expr.log.or]).
#include <pork/annotations.hpp>

#include <cstdint>

// reference: holds
bool count_large(std::uint8_t v, int& calls) {
  PORK_PRE(calls >= 0 && calls <= 10);
  PORK_POST(bool r, calls == PORK_OLD(calls) + 1 && r == (v > 100));
  calls += 1;
  return v > 100;
}

// reference: holds
int both(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == (a > 10 ? 1 : 0) + (a > 10 && b > 100 ? 10 : 0));
  int calls = 0;
  bool r = a > 10 && count_large(b, calls);
  return calls + (r ? 10 : 0);
}

// reference: holds
int either(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == (a > 10 ? 0 : 1) + (a > 10 || b > 100 ? 10 : 0));
  int calls = 0;
  bool r = a > 10 || count_large(b, calls);
  return calls + (r ? 10 : 0);
}

// The right operand of && does not always run: the claim that it does is
// false.
// reference: broken
int both_wrong(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r % 10 == 1);
  int calls = 0;
  bool r = a > 10 && count_large(b, calls);
  return calls + (r ? 10 : 0);
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

PORK_EXHAUSTIVE_CASES(
    {"count_large",
     [](std::uint8_t v, std::uint8_t c, Log& log) -> Outcome {
       int calls = c;
       if (!(calls <= 10)) return skip;
       int before = calls;
       bool r = count_large(v, calls);
       log.value("v", v);
       log.value("calls", calls);
       log.branch(r ? 1 : 0);
       return calls == before + 1 && r == (v > 100) ? holds : broken;
     }},
    {"both",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = both(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a > 10 ? 1 : 0);  // whether the right operand ran
       return r == (a > 10 ? 1 : 0) + (a > 10 && b > 100 ? 10 : 0) ? holds : broken;
     }},
    {"either",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = either(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a > 10 ? 0 : 1);  // whether the right operand ran
       return r == (a > 10 ? 0 : 1) + (a > 10 || b > 100 ? 10 : 0) ? holds : broken;
     }},
    {"both_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = both_wrong(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a > 10 ? 1 : 0);
       return r % 10 == 1 ? holds : broken;
     }})
#endif
