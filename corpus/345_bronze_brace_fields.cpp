// BRZ-7: en klammerinitiering av ett aggregat ger varje fält sitt eget
// element i det härledda flödet (`S s{a, b}`: s.y <- b), också nästlat, med
// baser, som tilldelning och på en temporär. En union, ett referensfält, en
// standardinitierare som läser objektet och ett element som läser målet ger
// som förut hela listan som ett värde. Fälten är delar av initieringen:
// den har verkan om något fält har det, och rapporteras en gång annars.
// Från stödmatrisen, P-47.
#include <array>
#include <pork/annotations.hpp>

struct S {
  int x;
  int y;
};
struct T {
  S s;
  int c;
};
struct B {
  int x;
};
struct D : B {
  int y;
};
struct Def {
  int x;
  int y = 7;
};
struct DefThis {
  int x;
  int y = x + 1;
};
struct A {
  int v[2];
  int z;
};

// rules: BRZ-7
// expect: bronze
int brace_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s{a, b};
  return s.y;
}

// rules: BRZ-7
// expect: bronze
int build_direct(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s{b, a};
  return s.x;
}

// rules: BRZ-7
// expect: bronze
int copy_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s1{a, b};
  const S s2 = s1;
  return s2.y;
}

// rules: BRZ-7
// expect: bronze
int swapped_fields(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s1{a, b};
  const S s3{s1.y, s1.x};
  return s3.x;
}

// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int both_fields(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s{a, b};
  return s.x + s.y;
}

// rules: BRZ-7
// expect: bronze
int equals_list(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s = {a, b};
  return s.y;
}

// rules: BRZ-7
// expect: bronze
int designated(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s{.x = a, .y = b};
  return s.y;
}

// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int nested_other_field(int a, int b, int c) {
  PORK_DEPENDS_RESULT(b, c);
  const T t{{a, b}, c};
  return t.s.x;
}

// rules: BRZ-7
// expect: bronze
int nested_fields(int a, int b, int c) {
  PORK_DEPENDS_RESULT(b, c);
  const T t{{a, b}, c};
  return t.s.y + t.c;
}

// rules: BRZ-7
// expect: bronze
int base_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const D d{{a}, b};
  return d.y;
}

// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int base_field_other(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const D d{{a}, b};
  return d.x;
}

// rules: BRZ-7
// expect: bronze
int default_member(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const Def d{a};
  return d.y + b;
}

// Standardinitieraren läser x: hela listan som ett värde.
// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int default_member_reads_object(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const DefThis d{a};
  return d.y + b;
}

// Ett arrayfält är en del: elementen läses tillsammans.
// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int array_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const A x{{a, b}, b};
  return x.v[1];
}

// rules: BRZ-7
// expect: bronze
int beside_array_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const A x{{a, a}, b};
  return x.z;
}

// rules: BRZ-7
// expect: bronze
int assign_list(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  S s{b, b};
  const int k = s.x;
  s = S{a, b};
  return s.y + k;
}

// Elementen läser målet: hela listan som ett värde.
// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int assign_reads_target(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  S s{a, b};
  s = S{s.y, s.x};
  return s.x;
}

// rules: BRZ-7
// expect: bronze
int temporary_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  return S{a, b}.y;
}

// rules: BRZ-7
// expect: stone: not bronze: the result depends on a, which PORK_DEPENDS does not allow
// expect-violation
int temporary_other_field(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  return S{a, b}.x;
}

// rules: BRZ-7
// expect: bronze
int structured_binding(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  const S s{a, b};
  const auto [p, q] = s;
  return q;
}

// rules: BRZ-7
// expect: stone
int unused_struct(int a, int b) {
  // expect-warning: the initialisation of 's' has no effect
  const S s{a, b};
  return a;
}

// En std-typ delas inte upp: fälten är interna, och arr[1] läses genom
// operator[]. Hela listan är ett värde (före rättningen: `return <- nothing`).
// rules: BRZ-7
// expect: stone: not bronze: the result depends on s, which PORK_DEPENDS does not allow
// expect-violation
int std_array_whole(int a, int s) {
  PORK_DEPENDS_RESULT(a);
  const std::array<int, 2> arr{a, s};
  return arr[1];
}
