// De delade hjälparna (granskning 2026-12-04, HJ1–HJ4): assert som inte är
// hela satsen, eget assert-makro, avvirtualiserade anrop, pekare stavade som
// std-iteratorer.
#include <array>
#include <cassert>

int g_count = 0;

// HJ1: det efter kommat granskas.
// rules: STN-49
// expect: not-stone
int comma_global(int x) {
  assert(x > 0), ++g_count;
  return x;
}
// rules: STN-49
// expect: stone
int plain_assert(int x) {
  assert(x > 0);
  return x;
}

// HJ2: clang avvirtualiserar till D::get, som skriver en global.
struct B {
  // rules: STN-52
  // expect: stone
  virtual int get() const { return 1; }
};
struct D final : B {
  // rules: STN-52
  // expect: not-stone: side effect inside expression: ++
  int get() const override { return ++g_count, 0; }
};
// rules: STN-52
// expect: not-stone
int upcast_final(const D& d) { return 10 / static_cast<const B&>(d).get(); }

// HJ3 / STN-167
using It = std::array<int, 4>::iterator;
struct Team {
  int score;
  int other;
};
// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic): int *
void field_step(Team& t) {
  It p = &t.score;
  ++p;
  *p = 0;
}
// rules: STN-167
// expect: stone: assuming
int real_iterator(std::array<int, 4>& a) {
  It p = a.begin();
  ++p;
  *p = 0;
  return a[0];
}

// HJ4: eget makro med namnet assert.
#undef assert
#define assert(c) (++g_count, (c) ? (void)0 : __assert_fail(#c, __FILE__, __LINE__, __extension__ __PRETTY_FUNCTION__))
// rules: STN-49
// expect: not-stone: uses variable 'g_count' with static storage
int own_macro_effect(int x) {
  assert(x > 0);
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"plain_assert", [] { return plain_assert(2) == 2 ? 0 : 1; }},
               {"real_iterator", [] { std::array<int, 4> a{1, 2, 3, 4}; return real_iterator(a) == 1 ? 0 : 1; }})
#endif
