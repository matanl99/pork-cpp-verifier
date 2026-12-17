// Pointers that may be null, passed to functions in another unit (STN-112).
// The call has the callee's summary from its own unit (STN-62), with what
// it requires non-null. A pointer argument to a call without a summary is
// assumed to be dereferenced; for a function of the program's own defined
// in another analysed unit, the caller may then instead assume that the
// callee does not dereference it unchecked, and the callee's facts decide.
#include "lib.hpp"

// rules: STN-112
// expect: stone: assuming
int from_array_slot(std::array<std::unique_ptr<Gauge>, 2>& slots) {
  slots[0] = std::make_unique<Gauge>();
  const Gauge* g = slots[0].get();
  return level_or_zero(g);
}

// rules: STN-112
// expect: stone
int from_null() { return level_or_zero(nullptr); }

// rules: STN-112
// expect: stone
int raise_none() {
  raise_if_any(nullptr);
  return 0;
}

// The callee dereferences it: rejected.
// rules: STN-112
// expect: not-stone: loans: passes nullptr, which may be null, to 'level_unchecked', which dereferences it
int null_to_unchecked() { return level_unchecked(nullptr); }

// rules: STN-112
// expect: not-stone: loans: passes 'g', which may be null, to 'level_through', which dereferences it
int maybe_to_through(const bool fill) {
  const Gauge local;
  const Gauge* g = fill ? &local : nullptr;
  return level_through(g);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"from_array_slot", [] { std::array<std::unique_ptr<Gauge>, 2> s; return from_array_slot(s) == 4 ? 0 : 1; }},
    {"from_null", [] { return from_null() == 0 ? 0 : 1; }},
    {"raise_none", [] { return raise_none() == 0 ? 0 : 1; }},
    {"null_to_unchecked", [] { return null_to_unchecked() == 4 ? 0 : 1; }},
    {"maybe_to_through", [] { return maybe_to_through(false) == 5 ? 0 : 1; }})
#endif
