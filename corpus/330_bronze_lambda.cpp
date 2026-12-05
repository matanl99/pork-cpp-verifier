// Bronze genom lokala lambdor: en const-lokal lambda ger samma flöde som utan
// const, och en lambda som anropas direkt ger flödet för sina fångster (P-37,
// P-41 i stödmatrisen, 2026-12-05). Varje form har ett felaktigt motstycke.

#include <pork/annotations.hpp>

// rules: BRZ-2
// expect: bronze
int by_value(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  static_cast<void>(b);
  const auto f = [a](int x) { return x + a; };
  return f(1);
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int by_value_bad(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  const auto f = [b](int x) { return x + b; };
  return f(a);
}

// rules: BRZ-2
// expect: bronze
void by_reference(int& out, int x) {
  PORK_DEPENDS(out, out, x);
  const auto add = [&out](int y) { out += y; };
  add(x);
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on y, which PORK_DEPENDS does not allow
// expect-violation
void by_reference_bad(int& out, int x, int y) {
  PORK_DEPENDS(out, out, x);
  const auto add = [&out, y](int z) { out += z + y; };
  add(x);
}

// En referensfångst läses när lambdan anropas, inte när den skapas: x kan ha
// fått b. (En mutable lambda är inte Stone.)
// rules: BRZ-2
// expect: bronze
int read_late(int a, int b) {
  PORK_DEPENDS_RESULT(a, b);
  int x = a;
  const auto f = [&x] { return x; };
  if (b > 0) x = b;
  return f();
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int read_late_bad(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  int x = a;
  const auto f = [&x] { return x; };
  if (b > 0) x = b;
  return f();
}

// rules: BRZ-2
// expect: bronze
int direct(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  static_cast<void>(b);
  return [a] { return a + 3; }();
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int direct_bad(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  return [a, b] { return a + b; }();
}
