// BRZ-7, F4 (granskning av FlowBuild 2026-12-04, beslut samma dag): en
// initiering vars anrop har verkan utanför programmets objekt (betrodd egen
// kod, port, kast) är ingen sats utan verkan, bara en oanvänd variabel.
// Ett anrop utan sådan verkan varnar som förut.

void sink(int);    // betrodd: kan skriva filer, databaser ...
int external(int);  // betrodd

struct Loud {
  int v;
  // rules: BRZ-7
  // expect: stone: assuming sink
  Loud(int a) : v(a) { sink(a); }
};
struct Quiet {
  int v;
  // rules: BRZ-7
  // expect: stone
  Quiet(int a) : v(a) {}
};
// rules: BRZ-7
// expect: stone
int pure(int a) { return a + 1; }

// rules: BRZ-7
// expect: stone: assuming sink
void raii(int a) { Loud l(a); }

// rules: BRZ-7
// expect: stone: assuming external
void result_unused(int a) { int y = external(a); }

// rules: BRZ-7
// expect: stone
void quiet(int a) {
  // expect-warning: the initialisation of 'q' has no effect
  Quiet q(a);
}

// rules: BRZ-7
// expect: stone
void pure_unused(int a) {
  // expect-warning: the initialisation of 'y' has no effect
  int y = pure(a);
}
