// pork-args: --silver
// En Silver-dom som tas tillbaka efter beviset (fixpunkten, SLV-52): ingen
// varning om död kod, Stone-antagandena kvar, modellens gränser borta
// (granskning av Silver 2026-12-04, SA2, SA3, SA7).
#include <pork/annotations.hpp>
#include <stdexcept>
#include <vector>

// rules: SLV-18
// expect: stone: not silver: postcondition of 'lies'
int lies(int x) {
  PORK_POST(int r, r >= 0);
  return x;
}

// SA2: `r < 0` nås (lies(-5)); ingen varning om död kod.
// rules: SLV-70
// expect: stone: not silver: relies on the unproven postcondition of 'lies'
int user(int x) {
  int r = lies(x);
  if (r < 0) return -1;
  return r;
}

// SA7: inget "std::vector size <= 16" på en Stone-dom.
// rules: SLV-18
// expect: stone: not silver: relies on the unproven postcondition of 'lies'; assuming std::vector::empty, type std::allocator, type std::vector
int user_vector(const std::vector<int>& v, int x) {
  int r = lies(x);
  if (v.empty()) return 0;
  return r;
}

// SA3: Stone-antagandet (throws) står kvar efter SLV-52.
#pragma clang diagnostic ignored "-Wtautological-constant-out-of-range-compare"
// rules: SLV-52
// expect: stone: not silver: line 41 is never reached in the proof: it needs more than the model's bounds (--vector-bound, --unwind) or is dead code; assuming throws std::runtime_error
int g(short a, int z) {
  PORK_PRE(z != 12345);
  if (z == 12345) throw std::runtime_error("x");
  if (a > 40000) return 10 / z;
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"user", [] { return user(-5) == -1 ? 0 : 1; }}, {"g", [] { return g(3, 1) == 3 ? 0 : 1; }})
#endif
