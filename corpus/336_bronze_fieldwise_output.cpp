// BRZ-2: en utdata som är en struct är skriven i sin helhet när varje fält
// (rekursivt, basklassernas fält med) skrivs på varje normal returväg. Då
// beror den inte på sitt ingångsvärde, och PORK_DEPENDS behöver inte nämna
// den själv. Gäller inte en union, en struct med referensfält eller
// namnlösa medlemmar, och ett arrayfält är en del för sig: där krävs en
// skrivning av helheten. Från
// testsamlingen, P-36 (`matrix/ref.cpp`: `set2`).
// pork-args: --no-warnings
#include <pork/annotations.hpp>

struct P {
  int x;
  int y;
};
struct N {
  P p;
  int z;
};
struct D : P {
  int z;
};
struct A {
  int v[2];
};

// rules: BRZ-2
// expect: bronze
void every_field(P& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.x = a;
  out.y = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void one_field(P& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.x = a;
}

// rules: BRZ-2
// expect: bronze
void both_branches(P& out, const int& a, bool c) {
  PORK_DEPENDS(out, a, c);
  if (c) {
    out.x = a;
    out.y = 1;
  } else {
    out.x = 2;
    out.y = a;
  }
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out
// expect-violation
void one_branch(P& out, const int& a, bool c) {
  PORK_DEPENDS(out, a, c);
  out.x = a;
  if (c) out.y = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out
// expect-violation
void early_return(P& out, const int& a, bool c) {
  PORK_DEPENDS(out, a, c);
  out.x = a;
  if (c) return;
  out.y = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out
// expect-violation
void in_loop(P& out, const int& a, const int& n) {
  PORK_DEPENDS(out, a, n);
  out.x = a;
  for (int i = 0; i < n; ++i) out.y = a;
}

// rules: BRZ-2
// expect: bronze
void nested_fields(N& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.p.x = a;
  out.p.y = a;
  out.z = 0;
}

// rules: BRZ-2
// expect: bronze
void nested_whole_part(N& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.p = P{a, a};
  out.z = 0;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out
// expect-violation
void nested_missing(N& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.p.x = a;
  out.z = 0;
}

// rules: BRZ-2
// expect: bronze
void with_base(D& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.x = a;
  out.y = a;
  out.z = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out
// expect-violation
void base_missing(D& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.x = a;
  out.z = a;
}

// Ett fält som läses innan det skrivs: det gamla värdet finns kvar i ett annat fält.
// rules: BRZ-2
// expect: stone: not bronze: out depends on out.y, which PORK_DEPENDS does not allow
// expect-violation
void read_before_write(P& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.x = out.y;
  out.y = a;
}

// En del av utdatan som utdata.
// rules: BRZ-2
// expect: bronze
void part_output(N& out, const int& a) {
  PORK_DEPENDS(out.p, a);
  out.p.x = a;
  out.p.y = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out
// expect-violation
void array_field(A& out, const int& a) {
  PORK_DEPENDS(out, a);
  out.v[0] = a;
  out.v[1] = a;
}
