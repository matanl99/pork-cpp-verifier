// Family 3: two calls with contracts that share state over time, and the
// same code with the body written in place.
#include <pork/annotations.hpp>

#include <cstdint>

struct Meter {
  int used = 0;
};

// reference: holds
void charge(Meter& m, int amount) {
  PORK_PRE(m.used >= 0 && m.used <= 1000 && amount >= 0 && amount <= 255);
  PORK_POST(void, m.used == PORK_OLD(m.used) + amount);
  m.used += amount;
}

// Two calls in a row: what the second call is given is what the first
// left. The callers' proofs use charge's contract.
// reference: holds
int charge_twice(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == a + b);
  Meter m;
  charge(m, a);
  charge(m, b);
  return m.used;
}

// The claim that the total stays below 256 is false.
// reference: broken
int charge_twice_wrong(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r < 256);
  Meter m;
  charge(m, a);
  charge(m, b);
  return m.used;
}

// The same with the body in place.
// reference: holds
int charge_twice_inline(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == a + b);
  Meter m;
  m.used += a;
  m.used += b;
  return m.used;
}

// A contract that keeps less than the body: charge_capped caps the total
// at 300 but only promises that it does not shrink. The caller's claim
// holds in every run, but not from the contracts.
// reference: holds
void charge_capped(Meter& m, int amount) {
  PORK_PRE(m.used >= 0 && m.used <= 300 && amount >= 0 && amount <= 255);
  PORK_POST(void, m.used >= PORK_OLD(m.used) && m.used <= 300);
  m.used = m.used + amount > 300 ? 300 : m.used + amount;
}

// reference: holds
int charge_capped_twice(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r <= 300 && r >= a);
  Meter m;
  charge_capped(m, a);
  charge_capped(m, b);
  return m.used;
}

// Holds in every run, but charge_capped's contract does not say that a
// charge of 0 keeps the total.
// reference: holds
int charge_capped_zero(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == (a > b ? a : b) || r <= 300);
  Meter m;
  charge_capped(m, a);
  charge_capped(m, 0);
  return m.used + 0 * b;
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

PORK_EXHAUSTIVE_CASES(
    {"charge",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       // a: the total so far (times four, to reach 1000), b: the amount.
       Meter m;
       m.used = a * 4;
       if (!(m.used <= 1000)) return skip;
       int before = m.used;
       charge(m, b);
       log.value("before", before);
       log.value("after", m.used);
       log.branch(b == 0 ? 0 : 1);
       return m.used == before + b ? holds : broken;
     }},
    {"charge_twice",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = charge_twice(a, b);
       log.value("r", r);
       log.branch(a + b > 255 ? 0 : 1);
       return r == a + b ? holds : broken;
     }},
    {"charge_twice_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = charge_twice_wrong(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a + b > 255 ? 0 : 1);
       return r < 256 ? holds : broken;
     }},
    {"charge_twice_inline",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = charge_twice_inline(a, b);
       log.value("r", r);
       log.branch(a + b > 255 ? 0 : 1);
       return r == a + b ? holds : broken;
     }},
    {"charge_capped",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       Meter m;
       m.used = a + a / 6;  // up to 297
       int before = m.used;
       charge_capped(m, b);
       log.value("before", before);
       log.value("after", m.used);
       log.branch(before + b > 300 ? 0 : 1);
       return m.used >= before && m.used <= 300 ? holds : broken;
     }},
    {"charge_capped_twice",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = charge_capped_twice(a, b);
       log.value("r", r);
       log.branch(a + b > 300 ? 0 : 1);
       return r <= 300 && r >= a ? holds : broken;
     }},
    {"charge_capped_zero",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = charge_capped_zero(a, b);
       log.value("r", r);
       log.branch(a > b ? 0 : 1);
       return r == (a > b ? a : b) || r <= 300 ? holds : broken;
     }})
#endif
