// P-31 över enheter (STN-89): ett std::unique_ptr<int>&-argument till en
// funktion i en annan enhet. Lånemodellen antar att det behålls bara där
// domen annars blir not-stone, och den anropades faktum avgör.
#include "lib.hpp"

// rules: STN-89
// expect: stone: assuming
int ot_ok() {
  auto p = std::make_unique<int>(1);
  touch(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'drop', defined in another unit, which may leave it empty
int ot_bad() {
  auto p = std::make_unique<int>(1);
  drop(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'maybe_drop', defined in another unit, which may leave it empty
int ot_maybe(bool c) {
  auto p = std::make_unique<int>(1);
  maybe_drop(p, c);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'move_out', defined in another unit, which may leave it empty
int ot_move() {
  auto p = std::make_unique<int>(1);
  move_out(p);
  return *p;
}

// release_it är inte Stone själv (STN-69), så anroparen inte heller.
// rules: STN-89
// expect: not-stone
int ot_release() {
  auto p = std::make_unique<int>(1);
  release_it(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'assign_null', defined in another unit, which may leave it empty
int ot_null() {
  auto p = std::make_unique<int>(1);
  assign_null(p);
  return *p;
}

// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'swap_empty', defined in another unit, which may leave it empty
int ot_swap() {
  auto p = std::make_unique<int>(1);
  swap_empty(p);
  return *p;
}

// Två steg bort: touch_then_drop (more.cpp) anropar drop (defs.cpp).
// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'touch_then_drop', defined in another unit, which may leave it empty
int ot_two_steps() {
  auto p = std::make_unique<int>(1);
  touch_then_drop(p);
  return *p;
}

// En funktion som inte analyseras.
// rules: STN-89
// expect: not-stone: loans: 'p' is passed to 'declared_only', defined in another unit, which is not analysed
int ot_unknown() {
  auto p = std::make_unique<int>(1);
  declared_only(p);
  return *p;
}

// Inget antagande behövs: domen är den som förut, utan villkor (p läses inte
// efter anropet), också när den anropade tömmer.
// rules: STN-89
// expect: stone: assuming
void ot_unused() {
  auto p = std::make_unique<int>(1);
  drop(p);
}

// Bara det antagande som behövs: q läses inte efter drop(q), p läses efter touch(p).
// rules: STN-89
// expect: stone: assuming
int ot_only_needed() {
  auto p = std::make_unique<int>(1);
  auto q = std::make_unique<int>(2);
  touch(p);
  drop(q);
  return *p;
}

// En parameter: kravet vid ingången (non-empty) står kvar för anroparen.
// rules: STN-89
// expect: stone: requires non-empty 'p'
int ot_param(std::unique_ptr<int>& p) {
  touch(p);
  return *p;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"ot_ok", [] { return ot_ok() == 2 ? 0 : 1; }},
    {"ot_bad", [] { return ot_bad(); }},
    {"ot_maybe", [] { return ot_maybe(true); }},
    {"ot_move", [] { return ot_move(); }},
    {"ot_release", [] { return ot_release(); }},
    {"ot_null", [] { return ot_null(); }},
    {"ot_swap", [] { return ot_swap(); }},
    {"ot_two_steps", [] { return ot_two_steps(); }},
    {"ot_unused", [] { ot_unused(); return 0; }},
    {"ot_only_needed", [] { return ot_only_needed() == 2 ? 0 : 1; }},
    {"ot_unknown", [] { return ot_unknown(); }},
    {"ot_param", [] { auto p = std::make_unique<int>(5); return ot_param(p) == 2 ? 0 : 1; }})
#endif
