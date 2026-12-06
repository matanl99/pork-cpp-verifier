// pork-args: --silver
// std-trust: builtin
//
// SLV-102: aggregatinitiering med parentes (`Label("tag")`) som
// klammerinitieringen, och lokala typalias (`using`, `typedef`) utan C-kod.
// Fallen dividerar med ett fält: en översättning som tappar eller hittar på
// ett värde syns som en division med noll som saknas eller tillkommer.
#include <utility>

struct Count { int value; };
struct Pair { int a; int b; };
struct Defaulted { int a; int b = 7; };
struct Outer { Pair p; int z; };

// rules: SLV-102
// expect: silver
int paren_one(int x) {
  Count a(x);
  return a.value == 0 ? 0 : 100 / a.value;
}
// rules: SLV-102
// expect: stone: not silver: division by zero
int paren_one_bad(int x) {
  Count a(0 * x);
  return 100 / a.value;
}
// Utelämnat fält: värdeinitierat (0).
// rules: SLV-102
// expect: stone: not silver: division by zero
int paren_omitted_zero() {
  Pair p(5);
  return 100 / p.b;
}
// Utelämnat fält med standardinitierare (7).
// rules: SLV-102
// expect: silver
int paren_omitted_default() {
  Defaulted d(0);
  return 100 / d.b;
}
// Nästlat aggregat, också det med parentes.
// rules: SLV-102
// expect: silver
int paren_nested() {
  Outer o(Pair(1, 2), 3);
  return 100 / o.p.b + 100 / o.z;
}
// rules: SLV-102
// expect: stone: not silver: division by zero
int paren_nested_bad() {
  Outer o(Pair(1), 3);
  return 100 / o.p.b;
}
// Som temporär i ett uttryck, som i ett större uttryck.
// rules: SLV-102
// expect: silver
int paren_temporary(int x) {
  Outer o{Pair(1, 2), x};
  return 100 / o.p.a;
}

// rules: SLV-102
// expect: silver: assuming std::pair::pair, type std::pair
int local_using(int x) {
  using Entry = std::pair<int, int>;
  Entry e(x, 2);
  return 100 / e.second;
}
// rules: SLV-102
// expect: stone: not silver: division by zero
int local_typedef(int x) {
  typedef Pair Two;
  Two t{x, 0};
  return 100 / t.b;
}
