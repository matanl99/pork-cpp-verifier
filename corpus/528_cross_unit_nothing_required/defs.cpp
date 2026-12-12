// The definitions. Each one either requires nothing of what its Slot holds,
// or requires it non-empty (STN-89).
#include "lib.hpp"

// rules: STN-89
// expect: stone: assuming
void fill(Slot& s, int v) { s.held = std::make_unique<Item>(Item{v}); }

// rules: STN-89
// expect: stone: assuming
int read_slot(const Slot& s) { return s.held ? s.held->value : 0; }

// rules: STN-89
// expect: stone: requires non-empty 's.held'
int read_unchecked(const Slot& s) { return s.held->value; }

// Handing the slot on within this unit: the requirement of the function it
// is handed to becomes this one's.
// rules: STN-89
// expect: stone: assuming
void pass_on(Slot& s) {
  if (read_slot(s) == 0) fill(s, 1);
}

// rules: STN-89
// expect: stone: requires non-empty 's.held'
void pass_on_unchecked(Slot& s) {
  if (read_unchecked(s) == 0) fill(s, 1);
}
