// BRZ-7: ett anrop av en lokal lambda använder kroppens eget flöde. Det
// kroppen skriver genom en fångst per referens på alla vägar skrivs helt, och
// resultatet beror bara på det kroppen läser. Från stödmatrisen, P-46.
// Varje form har ett felaktigt motstycke.

#include <pork/annotations.hpp>

struct Pair {
  int x;
  int y;
};

// rules: BRZ-7
// expect: bronze
void fill(int& out, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&out, b] { out = b; };
  f();
}

// rules: BRZ-7
// expect: bronze
void fill_auto(int& out, int b) {
  PORK_DEPENDS(out, b);
  auto f = [&out, b] { out = b; };
  f();
}

// rules: BRZ-7
// expect: stone: not bronze: out depends on a, which PORK_DEPENDS does not allow
// expect-violation
void fill_reads_more(int& out, int a, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&out, a, b] { out = a + b; };
  f();
}

// Skrivningen sker bara på en väg i kroppen: det gamla värdet finns kvar.
// rules: BRZ-7
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void fill_in_branch(int& out, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&out, b] {
    if (b > 0) out = b;
  };
  f();
}

// Anropet sker bara på en väg.
// rules: BRZ-7
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void call_in_branch(int& out, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&out, b] { out = b; };
  if (b > 1) f();
}

// Som ett anrop av en egen funktion med int&: initieringen skrivs över.
// rules: BRZ-7
// expect: stone: not bronze: the initialisation of 'r' at line
// expect-violation
int overwritten_initialisation(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  // expect-warning: the initialisation of 'r' has no effect
  int r = a;
  const auto f = [&r, b] { r = b; };
  f();
  return r;
}

// rules: BRZ-7
// expect: bronze
int argument(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const auto f = [a](int v) { return v; };
  return f(b);
}

// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int argument_and_capture(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const auto f = [a](int v) { return v + a; };
  return f(b);
}

// Fältet skrivs, inte hela objektet.
// rules: BRZ-7
// expect: bronze
void field(Pair& out, int b) {
  PORK_DEPENDS(out.x, b);
  const auto f = [&out, b] { out.x = b; };
  f();
}

// rules: BRZ-7
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void field_not_whole(Pair& out, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&out, b] { out.x = b; };
  f();
}

// Två lambdor som skriver samma plats: den sista avgör, och den första
// skrivningen har ingen verkan.
// rules: BRZ-7
// expect: stone: not bronze: out depends on b, which PORK_DEPENDS does not allow
// expect-violation
void last_one_wins_other_order(int& out, int b, int c) {
  PORK_DEPENDS(out, c);
  const auto f = [&out, b] { out = b; };
  const auto g = [&out, c] { out = c; };
  // expect-warning: the call of 'last_one_wins_other_order(int &, int, int)::(lambda)::operator()' has no effect
  g();
  f();
}

// En fångst per referens som läses: det gamla värdet följer med.
// rules: BRZ-7
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void read_then_write(int& out, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&out, b] { out = out + b; };
  f();
}

// rules: BRZ-7
// expect: bronze
void const_capture(int& out, const int& c) {
  PORK_DEPENDS(out, c);
  const auto f = [&out, &c] { out = c; };
  f();
}

// Standardfångst per referens.
// rules: BRZ-7
// expect: bronze
void default_capture(int& out, int b) {
  PORK_DEPENDS(out, b);
  const auto f = [&] { out = b; };
  f();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fill", [] { int o = 0; fill(o, 3); return o == 3 ? 0 : 1; }},
    {"argument", [] { return argument(1, 2) == 2 ? 0 : 1; }},
    {"field", [] { Pair p{0, 5}; field(p, 3); return p.x == 3 && p.y == 5 ? 0 : 1; }},
    {"const_capture", [] { int o = 0; const_capture(o, 4); return o == 4 ? 0 : 1; }},
    {"default_capture", [] { int o = 0; default_capture(o, 6); return o == 6 ? 0 : 1; }})
#endif
