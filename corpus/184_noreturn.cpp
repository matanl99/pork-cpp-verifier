// [[noreturn]] (STN-113): en funktion med attributet som når sitt slut är
// odefinierat beteende ([dcl.attr.noreturn]), och anroparna litar på att den
// inte gör det: efter `if (!p) die();` är p inte null. Hittat i en granskning
// (stödmatrisen, false_stone_noreturn).

#include <cstdlib>
#include <stdexcept>

struct Item {
  unsigned n;
};

// rules: STN-113
// expect: not-stone: [[noreturn]] function may return
[[noreturn]] void die() {}

// rules: STN-113
// expect: not-stone: [[noreturn]] function may return
__attribute__((noreturn)) void gnu_die() {}

// rules: STN-113
// expect: not-stone: [[noreturn]] function may return
[[noreturn]] void maybe_die(bool b) {
  if (b) std::abort();
}

struct Fail {
  // rules: STN-113
  // expect: not-stone: [[noreturn]] function may return
  [[noreturn]] static void now() {}
};

// rules: STN-113
// expect: not-stone: calls non-stone 'die'
unsigned guarded(const Item* p) {
  if (!p) die();
  return p->n;
}

// Giltiga former: varje väg slutar i abort, ett kast eller en annan
// noreturn-funktion.
// rules: STN-113
// expect: stone: assuming std::abort
[[noreturn]] void fail() { std::abort(); }

// rules: STN-113, STN-83
// expect: stone: assuming
[[noreturn]] void fail_throw() { throw std::runtime_error("fail"); }

// rules: STN-113
// expect: stone: assuming std::abort
[[noreturn]] void fail_either(bool b) {
  if (b) std::abort();
  fail();
}

// rules: STN-113, STN-112
// expect: stone: assuming std::abort
unsigned checked(const Item* p) {
  if (!p) fail();
  return p->n;
}

// A later declaration changes the control flow assumed at subsequent calls.
// rules: STN-113
// expect: not-stone: [[noreturn]] function may return
void stop() {}

// rules: STN-113
// expect: not-stone: calls non-stone 'stop'
int before_attribute(int x) {
  stop();
  return x;
}

__attribute__((noreturn)) void stop();

// rules: STN-113
// expect: not-stone: calls non-stone 'stop'
int caller(int x) {
  stop();
  return x;
}

// rules: STN-113
// expect: not-stone: calls non-stone 'stop'
int falls(int x) {
  if (x > 0) return 1;
  stop();
}

// rules: STN-113
// expect: stone
int ordinary(int x) { return x; }
int ordinary(int);

// rules: STN-113
// expect: stone
int ordinary_caller(int x) { return ordinary(x); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"guarded", [] { return static_cast<int>(guarded(nullptr)); }},
    {"checked", [] { Item i{0}; return static_cast<int>(checked(&i)); }})
#endif
