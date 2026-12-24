// SLV-74: en egen destruktor översätts som en metod och anropas där en lokal
// i ett block förstörs: vid blockets slut, vid return (efter värdet, före
// eftervillkoret) och vid break/continue, i omvänd deklarationsordning. Allt
// annat som kör den (temporärer, värdeparametrar, std-typer över klassen,
// klasser som förstör den som bas) översätts inte än; en lokal vars fält
// kör den förstörs fält för fält.
// pork-args: --silver
#include <optional>
#include <pork/annotations.hpp>

struct Div {
  int d = 1;
  int q = 0;
  // rules: SLV-74
  // expect: stone: not silver: division by zero
  ~Div() { q = 100 / d; }
};

struct SafeDiv {
  int d = 1;
  int q = 0;
  // rules: SLV-74
  // expect: silver
  PORK_INVARIANT(d != 0);
  // rules: SLV-74
  // expect: silver
  ~SafeDiv() { q = 100 / d; }
};

// rules: SLV-74
// expect: silver
int scope_ok(int x) {
  PORK_PRE(x != 0);
  {
    Div g{x};
  }
  return 1;
}

// rules: SLV-74
// expect: stone: not silver: division by zero
int scope_zero(int x) {
  {
    Div g{x};
  }
  return 1;
}

// Bara vägen genom return förstör z med d == x.
// rules: SLV-74
// expect: stone: not silver: division by zero
int early_return(int x) {
  Div g{1};
  if (x < 5) {
    Div z{x};
    return 0;
  }
  return 1;
}

// rules: SLV-74
// expect: silver
int early_return_ok(int x) {
  Div g{1};
  if (x > 5) {
    Div z{x};
    return 0;
  }
  return 1;
}

// Bara vägen genom break förstör z med d == x.
// rules: SLV-74
// expect: stone: not silver: division by zero
int loop_break(int x) {
  for (int i = 0; i < 2; ++i) {
    Div z{i == 1 ? x : 1};
    if (i == 1) break;
  }
  return 0;
}

// Bara vägen genom continue förstör z med d == x.
// rules: SLV-74
// expect: stone: not silver: division by zero
int loop_continue(int x) {
  int n = 0;
  for (int i = 0; i < 2; ++i) {
    Div z{i == 1 ? x : 1};
    if (i == 1) continue;
    n = n + 1;
  }
  return n;
}

// Omvänd ordning: b förstörs före a; a.q läses inte efteråt men felet nås.
// rules: SLV-74
// expect: stone: not silver: division by zero
int two_locals(int x) {
  Div a{x};
  Div b{2};
  return b.d;
}

// rules: SLV-74
// expect: silver
int safe_local(int x) {
  PORK_PRE(x != 0);
  SafeDiv s{x};
  return s.d;
}

// En return i en lambda förstör inte den omgivande funktionens lokaler: g
// förstörs en gång, vid slutet (d == x != 0).
// rules: SLV-74
// expect: silver
int lambda_return(int x) {
  PORK_PRE(x != 0);
  Div g{x};
  auto f = [](int k) {
    if (k > 0) return 1;
    return 2;
  };
  return f(x) + g.d * 0;
}

// rules: SLV-74
// expect: stone: not silver: division by zero
int switch_break(int x) {
  int r = 0;
  switch (x) {
    case 0: {
      Div z{x};
      r = 1;
      break;
    }
    default:
      r = 2;
  }
  return r;
}

// --- Översätts inte än ------------------------------------------------------------

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: temporary of type Div
int temporary(int x) { return Div{x}.d; }

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: parameter 'g' of type Div by value
int by_value(Div g) { return g.d; }

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: return of a local
Div returned(int x) {
  Div g{x};
  return g;
}

struct Holds {
  Div g;
};

// A field's destructor runs when the local holding it is destroyed.
// rules: SLV-74
// expect: stone: not silver: division by zero
int member(int x) {
  Holds h{{x}};
  return h.g.d;
}

// rules: SLV-74
// expect: silver
int member_ok(int x) {
  PORK_PRE(x != 0);
  Holds h{{x}};
  return h.g.d;
}

// rules: SLV-74
// expect: stone: not silver: cannot translate to C: std::reset on std::optional<Div>
void optional_reset(std::optional<Div>& o) { o.reset(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"scope_ok", [] { return scope_ok(3) == 1 ? 0 : 1; }},
    {"scope_zero", [] { return scope_zero(0) == 1 ? 0 : 1; }},
    {"early_return", [] { return early_return(0) == 0 ? 0 : 1; }},
    {"early_return_ok", [] { return early_return_ok(9) == 0 ? 0 : 1; }},
    {"loop_break", [] { return loop_break(0) == 0 ? 0 : 1; }},
    {"loop_continue", [] { return loop_continue(0) == 1 ? 0 : 1; }},
    {"two_locals", [] { return two_locals(0) == 2 ? 0 : 1; }},
    {"safe_local", [] { return safe_local(4) == 4 ? 0 : 1; }},
    {"lambda_return", [] { return lambda_return(3) == 1 ? 0 : 1; }},
    {"switch_break", [] { return switch_break(0) == 1 ? 0 : 1; }},
    {"temporary", [] { return temporary(0) == 0 ? 0 : 1; }},
    {"by_value", [] { return by_value(Div{0}) == 0 ? 0 : 1; }},
    {"returned", [] { return returned(1).d == 1 ? 0 : 1; }},
    {"member", [] { return member(0) == 0 ? 0 : 1; }},
    {"member_ok", [] { return member_ok(2) == 2 ? 0 : 1; }},
    {"optional_reset", [] { std::optional<Div> o{Div{0}}; optional_reset(o); return 0; }})
#endif
