// Pointers that may be null, passed to functions in another unit (STN-112).
// A pointer argument to a call without a summary is assumed to be
// dereferenced. For a function of the program's own defined in another
// analysed unit, the caller may instead assume that the callee does not
// dereference it unchecked; the callee's summary must then have no
// "requires non-null" for that parameter.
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
// expect: not-stone: loans: nullptr, which may be null, is passed to 'level_unchecked', defined in another unit, which may require it non-null
int null_to_unchecked() { return level_unchecked(nullptr); }

// rules: STN-112
// expect: not-stone: loans: 'g', which may be null, is passed to 'level_through', defined in another unit, which may require it non-null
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
