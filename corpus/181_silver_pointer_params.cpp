// pork-args: --silver
//
// Observerande pekare i Silver (SLV-50): C-pekare. En pekarparameter pekar på
// ett eget objekt med godtyckligt giltigt innehåll, eller är null när
// funktionen inte kräver annat (STN-112). Jämförelse mellan två pekare
// översätts inte än.

#include <pork/annotations.hpp>

struct Node {
  int value;
};

// rules: SLV-50, STN-112
// expect: silver: requires non-null 'n'
int read(const Node* n) { return n->value; }

// Utan krav får pekaren vara null i beviset.
// rules: SLV-50
// expect: silver
int value_or_zero(const Node* n) {
  if (n == nullptr) return 0;
  return n->value;
}

// Null prövas: grenen där n är null nås i beviset.
// rules: SLV-50
// expect: stone: not silver: division by zero
int divide_when_null(const Node* n, int d) {
  if (n == nullptr) return 10 / d;
  return n->value;
}

// rules: SLV-50
// expect: silver
int by_address(Node& a) { return read(&a); }

// En pekare till en const&-parameter (en kopia i C, samma innehåll).
// rules: SLV-50
// expect: silver
int by_const_reference(const Node& a) { return read(&a); }

// rules: SLV-50
// expect: silver
int by_checked(const Node* maybe) { return maybe ? read(maybe) : -1; }

// rules: SLV-50
// expect: silver
int local_pointer(Node& a, bool use) {
  const Node* p = use ? &a : nullptr;
  return p != nullptr ? p->value : 0;
}

// rules: SLV-50
// expect: silver: requires non-null 'b'
int repoint(const Node* a, const Node* b) {
  a = b;
  return a->value;
}

// Körtidsfel genom pekaren hittas som för en referens.
// rules: SLV-50
// expect: stone: not silver: arithmetic overflow on signed +
void overflow(Node* n) { n->value = n->value + 1; }

// Kontrakt: objektet bakom en T* får nya värden; i PORK_POST är n->value
// slutvärdet.
// rules: SLV-50, SLV-18
// expect: silver: requires non-null 'n'
void bump(Node* n) {
  PORK_PRE(n->value < 100);
  PORK_POST(void, n->value <= 100);
  n->value = n->value + 1;
}

// Efter första anropet vet anroparen bara `<= 100`: förvillkoret för det
// andra håller inte (kontraktet säger för lite, inte koden).
// rules: SLV-50, SLV-18
// expect: stone: not silver: precondition of 'bump'
int bump_twice(Node& a) {
  PORK_PRE(a.value < 50);
  bump(&a);
  bump(&a);
  return a.value;
}

// rules: SLV-50, SLV-18
// expect: silver
int bump_once(Node& a) {
  PORK_PRE(a.value < 50);
  bump(&a);
  return a.value;
}

// Bakom en const T* ändras inget.
// rules: SLV-50, SLV-18
// expect: silver: requires non-null 'n'
int reads(const Node* n) {
  PORK_POST(int r, r == n->value);
  return n->value;
}

// rules: SLV-50, SLV-18
// expect: silver
int reads_twice(const Node& a) { return reads(&a) - reads(&a); }

// rules: SLV-50
// expect: stone: not silver: cannot translate to C: pointer comparison
int same(const Node* a, const Node* b) { return a == b; }

// En pekarparameter som returneras (STN-11): {has, v} i C.
// rules: SLV-50, SLV-27
// expect: silver
const Node* pass_through(const Node* a) { return a; }

// rules: SLV-50, SLV-27
// expect: silver
int through(const Node& a) {
  const Node* p = pass_through(&a);
  return p != nullptr ? p->value - a.value : 0;
}

// `*n` som värde, som referensargument och bundet till en lokal referens.
// rules: SLV-50
// expect: silver
int by_reference(const Node& n) { return n.value; }

// rules: SLV-50
// expect: silver
int star_forms(const Node* n) {
  if (!n) return 0;
  const Node& r = *n;
  Node copy = *n;
  return by_reference(*n) - r.value + copy.value - (*n).value;
}
