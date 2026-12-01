// BRZ-7 med ett precisare flöde: satser utan verkan som tidigare doldes av
// en överskattning (alla element i u[*], en kopia av hela structen, en
// const-metod som läser hela objektet, `return;` i en void-funktion).
// pork-args: --no-warnings
#include <pork/annotations.hpp>

struct Out {
  int x;
  int y;
};

struct M {
  int x;
  int y;
  // rules: STN-1
  // expect: stone
  int get() const { return x; }
};

// --- inte bronze --------------------------------------------------------------

// rules: BRZ-7
// expect: stone: not bronze: the assignment to 'arr[1]' at line 28 has no effect
// expect-violation
int const_element(const int a, const int b) {
  PORK_DEPENDS_RESULT(a, b);
  int arr[2] = {a, b};
  arr[1] = 7;
  return arr[0];
}

// rules: BRZ-7
// expect: stone: not bronze: the assignment to 't.y' at line 38 has no effect
// expect-violation
int field_via_copy(const int a, const int b) {
  PORK_DEPENDS_RESULT(a, b);
  Out t{a, b};
  t.y = b + 1;
  const Out u = t;
  return u.x;
}

// rules: BRZ-7
// expect: stone: not bronze: the assignment to 'm.y' at line 49 has no effect
// expect-violation
int field_via_getter(const int a, const int b) {
  PORK_DEPENDS_RESULT(a, b);
  M m{a, b};
  m.y = 5;
  return m.get();
}

// rules: BRZ-7
// expect: stone: not bronze: the condition at line 59 has no effect
// expect-violation
void same_paths(Out& o, const int a, const int b) {
  PORK_DEPENDS(o, a, b);
  o = Out{a, a};
  if (b > 100) {
    return;
  }
}

// --- bronze -------------------------------------------------------------------

// Ett okänt index kan vara 1: skrivningen till arr[1] har verkan.
// rules: BRZ-7
// expect: bronze
int unknown_index(const int a, const int b, const int i) {
  PORK_DEPENDS_RESULT(a, b, i);
  PORK_PRE(i >= 0 && i < 2);
  int arr[2] = {0, 0};
  arr[1] = b;
  arr[i] = a;
  return arr[1];
}

// Ett tidigt `return;` som hoppar över en skrivning.
// rules: BRZ-7
// expect: bronze
void early_return(Out& o, const int a, const int b) {
  PORK_DEPENDS(o, a, b, o);
  if (b > 100) {
    return;
  }
  o = Out{a, a};
}
