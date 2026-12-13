// SLV-70: död kod som inte kan ge ett körtidsfel är en varning, inte "not
// silver". Död = aldrig nådd i en modell utan gränser (ingen storlek <=
// --vector-bound i programmet; loopar fäller beviset via unwinding
// assertions), så beviset täcker alla indata som förvillkoren tillåter.
// Ofarlig = `return;` eller `return` av en konstant som ryms i returtypen.
// Annars gäller SLV-52 som förut.
// pork-args: --silver
#include <climits>
#include <pork/annotations.hpp>
#include <vector>

// Vakten skrevs för int; med short kan summan aldrig svämma över.
// rules: SLV-70, SLV-52
// expect: silver
int add_short(short a, short b) {
  if (b > 0 && a > INT_MAX - b) {
    // expect-warning: this statement is never reached (dead code)
    return 0;
  }
  return a + b;
}

// rules: SLV-70, SLV-52
// expect: silver
int below_ten(int x) {
  PORK_PRE(x >= 0 && x < 10);
  // expect-warning: this statement is never reached (dead code)
  if (x >= 10) return -1;
  return x * 2;
}

// rules: SLV-70, SLV-52
// expect: silver
void nothing(unsigned char c) {
  // expect-warning: the condition has no effect
  // expect-warning: this statement is never reached (dead code)
  if (c > 255) return;
}

// Loopen nås helt inom --unwind: i blir aldrig 5.
// rules: SLV-70, SLV-52
// expect: silver
int three(int x) {
  for (int i = 0; i < 3; ++i)
    // expect-warning: this statement is never reached (dead code)
    if (i == 5) return 0;
  return x / 2;
}

// Död kod som kunde ge ett fel: fortfarande not silver.
// rules: SLV-70, SLV-52
// expect: stone: not silver: line 54 is never reached in the proof
int dead_division(short a, int z) {
  if (a > 40000) return 10 / z;
  return a;
}

// Konstanten ryms inte i returtypen.
// rules: SLV-70, SLV-52
// expect: stone: not silver: line 62 is never reached in the proof
signed char dead_narrowing(unsigned char c) {
  if (c > 255) return 300;
  return 1;
}

// Gränsen i modellen: grenen nås med fler än --vector-bound element. Modell B
// (SLV-130), där vectorn har vilken storlek som helst, når den.
// rules: SLV-70, SLV-52, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int bounded(const std::vector<int>& v) {
  if (v.size() > 16) return 0;
  return static_cast<int>(v.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"add_short", [] { return add_short(SHRT_MAX, SHRT_MAX) == 2 * SHRT_MAX ? 0 : 1; }},
    {"below_ten", [] { return below_ten(9) == 18 ? 0 : 1; }},
    {"nothing", [] { nothing(255); return 0; }},
    {"three", [] { return three(8) == 4 ? 0 : 1; }},
    {"dead_division", [] { return dead_division(SHRT_MAX, 0) == SHRT_MAX ? 0 : 1; }},
    {"dead_narrowing", [] { return dead_narrowing(255) == 1 ? 0 : 1; }},
    {"bounded", [] { std::vector<int> v(17); return bounded(v) == 0 ? 0 : 1; }})
#endif
