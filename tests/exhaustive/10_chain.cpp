// Family 10: three calls with contracts that share state, with a strong
// and a weakened contract in the middle, and the same code with the bodies
// written in place.
#include <pork/annotations.hpp>

#include <cstdint>

struct Tank {
  int level = 0;
};

// reference: holds
void fill(Tank& t, int n) {
  PORK_PRE(t.level >= 0 && t.level <= 300 && n >= 0 && n <= 100);
  PORK_POST(void, t.level == PORK_OLD(t.level) + n);
  t.level += n;
}

// reference: holds
void drain(Tank& t, int n) {
  PORK_PRE(t.level >= 0 && t.level <= 400 && n >= 0 && n <= 100);
  PORK_POST(void, t.level == (PORK_OLD(t.level) > n ? PORK_OLD(t.level) - n : 0));
  t.level = t.level > n ? t.level - n : 0;
}

// The same body as drain, with a weaker contract.
// reference: holds
void drain_weak(Tank& t, int n) {
  PORK_PRE(t.level >= 0 && t.level <= 400 && n >= 0 && n <= 100);
  PORK_POST(void, t.level >= 0 && t.level <= PORK_OLD(t.level));
  t.level = t.level > n ? t.level - n : 0;
}

// reference: holds
int cycle(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == ((a % 101) > (b % 101) ? (a % 101) - (b % 101) : 0) + (a % 101));
  Tank t;
  fill(t, a % 101);
  drain(t, b % 101);
  fill(t, a % 101);
  return t.level;
}

// Holds in every run, but drain_weak's contract does not give the exact
// level: Silver cannot prove it from the contracts.
// reference: holds
int cycle_weak(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == ((a % 101) > (b % 101) ? (a % 101) - (b % 101) : 0) + (a % 101));
  Tank t;
  fill(t, a % 101);
  drain_weak(t, b % 101);
  fill(t, a % 101);
  return t.level;
}

// The level reaches 200 (a = 100, b = 0): the claim r < 200 is false.
// reference: broken
int cycle_wrong(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r < 200);
  Tank t;
  fill(t, a % 101);
  drain(t, b % 101);
  fill(t, a % 101);
  return t.level;
}

// reference: holds
int cycle_inline(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == ((a % 101) > (b % 101) ? (a % 101) - (b % 101) : 0) + (a % 101));
  int level = 0;
  level += a % 101;
  level = level > b % 101 ? level - b % 101 : 0;
  level += a % 101;
  return level;
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

namespace {
int expected(std::uint8_t a, std::uint8_t b) {
  int x = a % 101, y = b % 101;
  return (x > y ? x - y : 0) + x;
}
}  // namespace

PORK_EXHAUSTIVE_CASES(
    {"fill",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       Tank t;
       t.level = a;
       if (!(b <= 100)) return skip;
       fill(t, b);
       log.value("level", t.level);
       log.branch(b == 0 ? 0 : 1);
       return t.level == a + b ? holds : broken;
     }},
    {"drain",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       Tank t;
       t.level = a;
       if (!(b <= 100)) return skip;
       drain(t, b);
       log.value("level", t.level);
       log.branch(a > b ? 0 : 1);
       return t.level == (a > b ? a - b : 0) ? holds : broken;
     }},
    {"drain_weak",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       Tank t;
       t.level = a;
       if (!(b <= 100)) return skip;
       drain_weak(t, b);
       log.value("level", t.level);
       log.branch(a > b ? 0 : 1);
       return t.level >= 0 && t.level <= a ? holds : broken;
     }},
    {"cycle",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = cycle(a, b);
       log.value("r", r);
       log.branch(a % 101 > b % 101 ? 0 : 1);
       return r == expected(a, b) ? holds : broken;
     }},
    {"cycle_weak",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = cycle_weak(a, b);
       log.value("r", r);
       log.branch(a % 101 > b % 101 ? 0 : 1);
       return r == expected(a, b) ? holds : broken;
     }},
    {"cycle_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = cycle_wrong(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a % 101 > b % 101 ? 0 : 1);
       return r < 200 ? holds : broken;
     }},
    {"cycle_inline",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = cycle_inline(a, b);
       log.value("r", r);
       log.branch(a % 101 > b % 101 ? 0 : 1);
       return r == expected(a, b) ? holds : broken;
     }})
#endif
