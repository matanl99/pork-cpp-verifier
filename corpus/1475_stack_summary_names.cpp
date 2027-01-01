// SLV-251: a stack summary line may name a function without a body by its
// mangled name or as Pork prints it, so a name can be copied from a
// reason into the file (1475_stack_summary_names.stack.txt). The frames
// are in 1475_stack_summary_names.frames, written by hand in clang's form;
// the contracts of the tally functions in 1475_stack_summary_names.contracts.c.
// pork-args: --silver
#include <pork/annotations.hpp>

namespace tally {
PORK_TRUSTED int bump(int x) noexcept;
PORK_TRUSTED int bump(long x) noexcept;
PORK_TRUSTED int reset() noexcept;
PORK_TRUSTED int drop() noexcept;
}  // namespace tally

// `stack tally::bump 48` holds for both overloads: 16 + max(128, 8 + 48).
// rules: SLV-251
// expect-stack: <= 144 bytes (frames from
// expect: silver: stack of tally::bump <= 48
int both(int x) {
  return tally::bump(x) + tally::bump(static_cast<long>(x));
}

// Both spellings are given for reset; the mangled line (16) wins over
// `stack tally::reset 400`: 16 + max(128, 8 + 16).
// rules: SLV-251
// expect-stack: <= 144 bytes (frames from
// expect: silver: stack of _ZN5tally5resetEv <= 16
int again() {
  return tally::reset();
}

// No line names drop in either spelling; the reason names it as the
// file accepts it.
// rules: SLV-251
// expect-stack: unknown (tally::drop has no frame size)
// expect: silver: assuming the contract of tally::drop
int gone() {
  return tally::drop();
}
