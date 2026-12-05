// BRZ-2: en lokal pekares värde är vilket objekt den pekar på, inte målets
// värde när adressen togs. En läsning genom pekaren tar målens värden när den
// sker (P-45, från stödmatrisen). Där pekarens värde lämnas vidare (ett
// argument) följer målens värden just då med: `rd(q)` efter `x = b` beror på
// b (före P-45 ett hål: skrivningen räknades som utan verkan).
// Varje form har ett felaktigt motstycke.

#include <pork/annotations.hpp>

struct S {
  int x;
  int y;
};

struct G {
  int v;
  // rules: STN-1
  // expect: stone
  int get() const { return v; }
};

// rules: STN-1
// expect: bronze
int rd(const int* p) {
  PORK_DEPENDS_RESULT(p);
  if (p == nullptr) return 0;
  return *p;
}

// rules: BRZ-2
// expect: bronze
int after_write(int& x, int b) {
  PORK_DEPENDS_RESULT(b);
  const int* q = &x;
  x = b;
  return *q;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int after_write_bad(int& x, int b) {
  PORK_DEPENDS_RESULT(x);
  const int* q = &x;
  x = b;
  return *q;
}

// rules: BRZ-2
// expect: bronze
int whole_struct(S& s, int b) {
  PORK_DEPENDS_RESULT(b);
  const int* q = &s.x;
  s = S{b, b};
  return *q;
}

// rules: BRZ-2
// expect: bronze
int struct_pointer(S& s, int b) {
  PORK_DEPENDS_RESULT(b);
  const S* q = &s;
  s = S{b, b};
  return q->x;
}

// rules: BRZ-2
// expect: bronze
int method(G& g, int b) {
  PORK_DEPENDS_RESULT(b);
  const G* q = &g;
  g = G{b};
  return q->get();
}

// Skrivningen sker bara på en väg: det gamla värdet finns kvar.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
int write_in_branch(int& x, int b) {
  PORK_DEPENDS_RESULT(b);
  const int* q = &x;
  if (b > 0) x = b;
  return *q;
}

// Villkoret väljer målet: resultatet beror på det.
// rules: BRZ-2
// expect: bronze
int select(int a, int c, int b) {
  PORK_DEPENDS_RESULT(a, c, b);
  int x = a;
  const int* q = b > 0 ? &x : &c;
  return *q;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int select_bad(int a, int c, int b) {
  PORK_DEPENDS_RESULT(a, c);
  int x = a;
  const int* q = b > 0 ? &x : &c;
  return *q;
}

// Indexet väljer målet.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on i, which PORK_DEPENDS does not allow
// expect-violation
int index_bad(int a, int i) {
  PORK_DEPENDS_RESULT(a);
  const int arr[3] = {a, a, a};
  if (i < 0 || i > 2) return 0;
  const int* q = &arr[i];
  return *q;
}

// En jämförelse beror bara på adresserna.
// rules: BRZ-2
// expect: bronze
int compare(int& x, int& y, int b) {
  PORK_DEPENDS_RESULT(b);
  const int* q = &x;
  const int* r = b > 0 ? &x : &y;
  return q == r ? 1 : 0;
}

// Pekaren som argument: målets värde vid anropet.
// rules: BRZ-2
// expect: bronze
int as_argument(int& x, int b) {
  PORK_DEPENDS_RESULT(b);
  const int* q = &x;
  x = b;
  return rd(q);
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int as_argument_bad(int& x, int b) {
  PORK_DEPENDS_RESULT(x);
  const int* q = &x;
  x = b;
  return rd(q);
}

// En pekare inom parentes i ett villkor (`if ((q))`): bara pekarens värde
// (förut en krasch i addressOnly).
// rules: BRZ-2
// expect: bronze
int paren_condition(const int& a) {
  PORK_DEPENDS_RESULT(a);
  int x = a;
  const int* q = &x;
  if ((q)) return *q;
  return 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"after_write", [] { int x = 1; return after_write(x, 2) == 2 ? 0 : 1; }},
    {"whole_struct", [] { S s{1, 1}; return whole_struct(s, 2) == 2 ? 0 : 1; }},
    {"struct_pointer", [] { S s{1, 1}; return struct_pointer(s, 2) == 2 ? 0 : 1; }},
    {"method", [] { G g{1}; return method(g, 2) == 2 ? 0 : 1; }},
    {"select", [] { return select(1, 2, 3) == 1 && select(1, 2, -3) == 2 ? 0 : 1; }},
    {"compare", [] { int x = 0, y = 0; return compare(x, y, 1) == 1 && compare(x, y, -1) == 0 ? 0 : 1; }},
    {"as_argument", [] { int x = 1; return as_argument(x, 2) == 2 ? 0 : 1; }})
#endif
