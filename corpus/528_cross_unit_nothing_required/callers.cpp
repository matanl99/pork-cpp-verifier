// Calls into another unit with a reference to something holding an empty
// owner (STN-89). A call without a summary is assumed to dereference
// everything it can reach. For a reference argument to a function of the
// program's own defined in another analysed unit, the caller may instead
// assume that the callee requires nothing of what the argument holds; the
// callee's summary must then have no requirement on that parameter. After
// the call the argument may hold anything.
#include "lib.hpp"

// An empty slot handed to the other unit to be filled, then read with a check.
// rules: STN-89
// expect: stone: assuming
int fill_then_read() {
  Slot s;
  fill(s, 3);
  return read_slot(s);
}

// rules: STN-89
// expect: stone: assuming
int read_empty() {
  const Slot s;
  return read_slot(s);
}

// rules: STN-89
// expect: stone: assuming
int pass_on_empty() {
  Slot s;
  pass_on(s);
  return s.held ? s.held->value : 0;
}

// The callee requires the owner non-empty: rejected.
// rules: STN-89
// expect: not-stone: loans: 's', which may be empty, is passed to 'read_unchecked', defined in another unit, which may require it non-empty
int read_empty_unchecked() {
  const Slot s;
  return read_unchecked(s);
}

// rules: STN-89
// expect: not-stone: loans: 's', which may be empty, is passed to 'pass_on_unchecked', defined in another unit, which may require it non-empty
int pass_on_empty_unchecked() {
  Slot s;
  pass_on_unchecked(s);
  return 0;
}

// After the call the slot may hold anything: a dereference without a check
// is rejected (with the reason found without the assumption).
// rules: STN-89
// expect: not-stone: loans: passes 's', which may be empty, to 'fill'
int fill_then_dereference() {
  Slot s;
  fill(s, 3);
  return s.held->value;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fill_then_read", [] { return fill_then_read() == 3 ? 0 : 1; }},
    {"read_empty", [] { return read_empty() == 0 ? 0 : 1; }},
    {"pass_on_empty", [] { return pass_on_empty() == 1 ? 0 : 1; }},
    {"read_empty_unchecked", [] { return read_empty_unchecked() == 7 ? 0 : 1; }},
    {"pass_on_empty_unchecked", [] { return pass_on_empty_unchecked() == 0 ? 0 : 1; }},
    {"fill_then_dereference", [] { return fill_then_dereference() == 3 ? 0 : 1; }})
#endif
