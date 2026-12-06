// SLV-81: varje loop i källan (while, do, for, range-for) får en varvräknare
// med en kontroll först i kroppen. Kroppen får köras lika många gånger som cbmc
// tillåter med --unwind=K: K - 1 varv för while, for och range-for, K för do.
// Samma domar som utan räknaren, med cbmc och ESBMC; räknaren gör gränsen
// synlig också för en bevisare som inte visar terminering.
// pork-args: --silver --unwind=4
#include <array>

// rules: SLV-81
// expect: silver
int while3() {
  int i = 0;
  while (i < 3) ++i;
  return i;
}

// rules: SLV-81
// expect: stone: not silver: loop may need more than 4 iterations (raise --unwind)
int while4() {
  int i = 0;
  while (i < 4) ++i;
  return i;
}

// rules: SLV-81
// expect: silver
int for3() {
  int s = 0;
  for (int i = 0; i < 3; ++i) s += i;
  return s;
}

// P-15: antalet varv står i koden (4), så räknarens gräns är 4.
// rules: SLV-81
// expect: silver: assuming loop at line 38: 4 iterations
int for4() {
  int s = 0;
  for (int i = 0; i < 4; ++i) s += i;
  return s;
}

// Räknaren deklareras före loopen: inget konstant antal varv, --unwind.
// rules: SLV-81
// expect: stone: not silver: loop may need more than 4 iterations (raise --unwind)
int for4_open() {
  int s = 0;
  int i = 0;
  for (; i < 4; ++i) s += i;
  return s;
}

// do: kroppen körs innan villkoret prövas, fyra varv går.
// rules: SLV-81
// expect: silver
int do4() {
  int i = 0;
  do {
    ++i;
  } while (i < 4);
  return i;
}

// rules: SLV-81
// expect: stone: not silver: loop may need more than 4 iterations (raise --unwind)
int do5() {
  int i = 0;
  do {
    ++i;
  } while (i < 5);
  return i;
}

// continue hoppar inte över räknaren.
// rules: SLV-81
// expect: stone: not silver: loop may need more than 4 iterations (raise --unwind)
int with_continue() {
  int i = 0, odd = 0;
  while (i < 6) {
    ++i;
    if (i % 2 == 0) continue;
    ++odd;
  }
  return odd;
}

// Den inre räknaren börjar om för varje varv i den yttre.
// rules: SLV-81
// expect: silver
int nested() {
  int s = 0;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) s += 1;
  return s;
}

// rules: SLV-81
// expect: silver: assuming
int range3(const std::array<int, 3>& a) {
  int s = 0;
  for (int x : a) s += x % 100;
  return s;
}

// P-15: fyra element i typen, så räknarens gräns är 4.
// rules: SLV-81
// expect: silver: assuming loop at line 109: 4 iterations
int range4(const std::array<int, 4>& a) {
  int s = 0;
  for (int x : a) s += x % 100;
  return s;
}

// En loop som aldrig slutar för k != 0.
// rules: SLV-81, SLV-16
// expect: stone: not silver: loop may need more than 4 iterations (raise --unwind)
int spin(int k) {
  // expect-warning: the condition has no effect
  while (k != 0) {
  }
  return k;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"while3", [] { return while3() == 3 ? 0 : 1; }},
    {"while4", [] { return while4() == 4 ? 0 : 1; }},
    {"for3", [] { return for3() == 3 ? 0 : 1; }},
    {"for4", [] { return for4() == 6 ? 0 : 1; }},
    {"do4", [] { return do4() == 4 ? 0 : 1; }},
    {"do5", [] { return do5() == 5 ? 0 : 1; }},
    {"with_continue", [] { return with_continue() == 3 ? 0 : 1; }},
    {"nested", [] { return nested() == 9 ? 0 : 1; }},
    {"range3", [] { return range3({1, 2, 3}) == 6 ? 0 : 1; }},
    {"range4", [] { return range4({1, 2, 3, 4}) == 10 ? 0 : 1; }},
    {"spin", [] { return spin(0); }})
#endif
