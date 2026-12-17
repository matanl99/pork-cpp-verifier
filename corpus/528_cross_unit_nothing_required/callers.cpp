// Calls into another unit with a reference to something holding an empty
// owner (STN-89). The call has the callee's summary from its own unit
// (STN-62): what it requires non-empty, and what it leaves non-empty. A
// call without a summary is assumed to dereference everything it can reach;
// for a reference argument to a function of the program's own defined in
// another analysed unit, the caller may then instead assume that the callee
// requires nothing of what the argument holds, and the callee's facts
// decide.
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
// expect: not-stone: loans: passes 's.held', which may be empty, to 'read_unchecked', which assumes it is not
int read_empty_unchecked() {
  const Slot s;
  return read_unchecked(s);
}

// rules: STN-89
// expect: not-stone: loans: passes 's.held', which may be empty, to 'pass_on_unchecked', which assumes it is not
int pass_on_empty_unchecked() {
  Slot s;
  pass_on_unchecked(s);
  return 0;
}

// fill leaves the slot non-empty (its summary): a dereference without a
// check is fine.
// rules: STN-62, STN-89
// expect: stone: assuming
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
