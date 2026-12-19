// Family 5: std::optional: empty, a stored zero and another value, before
// and after reset; which branch takes the fallback.
#include <pork/annotations.hpp>

#include <cstdint>
#include <optional>

// a % 3 chooses: empty, a stored 0, or b.
// reference: holds
int pick(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == (a % 3 == 0 ? 300 : a % 3 == 1 ? 0 : b));
  std::optional<int> o;
  if (a % 3 == 1) o = 0;
  else if (a % 3 == 2) o = b;
  return o.value_or(300);
}

// reference: holds
int after_reset(std::uint8_t a, std::uint8_t b) {
  PORK_POST(int r, r == (a % 2 == 1 ? -1 : b));
  std::optional<int> o = b;
  if (a % 2 == 1) o.reset();
  return o.has_value() ? *o : -1;
}

// A stored zero is a value, not the fallback: the claim that 0 gives the
// fallback is false.
// reference: broken
int zero_is_empty_wrong(std::uint8_t, std::uint8_t b) {
  PORK_POST(int r, r == (b == 0 ? 300 : b));
  std::optional<int> o = b;
  return o.value_or(300);
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

PORK_EXHAUSTIVE_CASES(
    {"pick",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = pick(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a % 3);
       return r == (a % 3 == 0 ? 300 : a % 3 == 1 ? 0 : b) ? holds : broken;
     }},
    {"after_reset",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = after_reset(a, b);
       log.value("a", a);
       log.value("b", b);
       log.value("r", r);
       log.branch(a % 2);
       return r == (a % 2 == 1 ? -1 : b) ? holds : broken;
     }},
    {"zero_is_empty_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       int r = zero_is_empty_wrong(a, b);
       log.value("b", b);
       log.value("r", r);
       log.branch(b == 0 ? 0 : 1);
       return r == (b == 0 ? 300 : b) ? holds : broken;
     }})
#endif
