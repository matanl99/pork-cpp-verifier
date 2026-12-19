// Family 7: loops proved by induction (SLV-125) against a plain reference
// loop: zero rounds, an early stop, and more rounds than --unwind (64)
// allows, so that a Silver verdict comes from the induction.
#include <pork/annotations.hpp>

#include <cstddef>
#include <cstdint>

// reference: holds
long add_step(long st, std::size_t k) {
  PORK_PRE(k <= 255 && st >= 0 && st <= 6 * static_cast<long>(k));
  PORK_POST(long r, r >= 0 && r <= 6 * (static_cast<long>(k) + 1));
  return st + static_cast<long>(k % 7);
}

// reference: holds
long total(std::uint8_t a, std::uint8_t) {
  PORK_POST(long r, r >= 0 && r <= 6 * static_cast<long>(a));
  std::size_t n = a;
  long st = 0;
  for (std::size_t k = 0; k < n; ++k) st = add_step(st, k);
  return st;
}

// The contract gives r <= 6n, not the exact sum, and the claim r < 3n is
// false even for the real sum (n = 0, n = 7).
// reference: broken
long total_wrong(std::uint8_t a, std::uint8_t) {
  PORK_POST(long r, r < 3 * static_cast<long>(a));
  std::size_t n = a;
  long st = 0;
  for (std::size_t k = 0; k < n; ++k) st = add_step(st, k);
  return st;
}

// reference: holds
bool add_below(long& st, std::size_t k, long limit) {
  PORK_PRE(k <= 255 && st >= 0 && st <= 6 * static_cast<long>(k) && limit >= 0 && limit <= 255);
  PORK_POST(bool ok, st >= 0 && st <= 6 * (static_cast<long>(k) + 1));
  if (st > limit) return false;
  st += static_cast<long>(k % 7);
  return true;
}

// Stops early once the sum passes b.
// reference: holds
long total_until(std::uint8_t a, std::uint8_t b) {
  PORK_POST(long r, r >= 0 && r <= 6 * static_cast<long>(a));
  std::size_t n = a;
  long st = 0;
  for (std::size_t k = 0; k < n; ++k)
    if (!add_below(st, k, b)) break;
  return st;
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

PORK_EXHAUSTIVE_CASES(
    {"add_step",
     [](std::uint8_t k, std::uint8_t s, Log& log) -> Outcome {
       long st = s;
       if (!(st <= 6 * static_cast<long>(k))) return skip;
       long r = add_step(st, k);
       log.value("st", st);
       log.value("k", k);
       log.value("r", r);
       log.branch(k % 7 == 0 ? 0 : 1);
       return r >= 0 && r <= 6 * (static_cast<long>(k) + 1) ? holds : broken;
     }},
    {"total",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       long r = total(a, b);
       long sum = 0;
       for (int k = 0; k < a; ++k) sum += k % 7;
       log.value("a", a);
       log.value("r", r);
       log.branch(a == 0 ? 0 : a > 64 ? 2 : 1);
       return r == sum && r <= 6 * static_cast<long>(a) ? holds : broken;
     }},
    {"total_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       long r = total_wrong(a, b);
       log.value("a", a);
       log.value("r", r);
       log.branch(a == 0 ? 0 : a > 64 ? 2 : 1);
       return r < 3 * static_cast<long>(a) ? holds : broken;
     }},
    {"add_below",
     [](std::uint8_t k, std::uint8_t limit, Log& log) -> Outcome {
       // the state: every value allowed for this k, in steps of k.
       for (long st0 = 0; st0 <= 6 * static_cast<long>(k); st0 += k == 0 ? 1 : k) {
         long st = st0;
         bool ok = add_below(st, k, limit);
         log.branch(ok ? 1 : 0);
         if (!(st >= 0 && st <= 6 * (static_cast<long>(k) + 1))) {
           log.value("st0", st0);
           log.value("st", st);
           return broken;
         }
       }
       return holds;
     }},
    {"total_until",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       long r = total_until(a, b);
       long sum = 0;
       bool stopped = false;
       for (int k = 0; k < a; ++k) {
         if (sum > b) {
           stopped = true;
           break;
         }
         sum += k % 7;
       }
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(stopped ? 0 : 1);
       return r == sum && r >= 0 && r <= 6 * static_cast<long>(a) ? holds : broken;
     }})
#endif
