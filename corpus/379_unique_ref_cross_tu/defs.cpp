// Definitionerna. Om en funktion lämnar sin std::unique_ptr<int>&-parameter
// som den var följer med som ett faktum till anroparna i callers.cpp
// (STN-89, P-31 över enheter).
#include "lib.hpp"

// En kontroll gör inte parametern tömd (P-31).
// rules: STN-89
// expect: stone: assuming
void touch(std::unique_ptr<int>& p) {
  if (p) *p = 2;
}

// rules: STN-89
// expect: stone: assuming
void drop(std::unique_ptr<int>& p) { p.reset(); }

// rules: STN-89
// expect: stone: assuming
void maybe_drop(std::unique_ptr<int>& p, bool c) {
  if (c) p.reset();
}

// rules: STN-89
// expect: stone: assuming
void move_out(std::unique_ptr<int>& p) {
  std::unique_ptr<int> q = std::move(p);
  if (q) *q = 3;
}

// release() lämnar p tom (minnet läcker, men det är inte lånemodellens sak).
// rules: STN-69
// expect: not-stone
void release_it(std::unique_ptr<int>& p) { (void)p.release(); }

// rules: STN-89
// expect: stone: assuming
void assign_null(std::unique_ptr<int>& p) { p = nullptr; }

// rules: STN-89
// expect: stone: assuming
void swap_empty(std::unique_ptr<int>& p) {
  std::unique_ptr<int> e;
  p.swap(e);
}
