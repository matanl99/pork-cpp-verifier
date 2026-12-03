// STN-145: en kedja av anrop som returnerar *this (STN-73): objektet i det
// yttre anropet är resultatet av det inre, en väg till samma objekt. Det inre
// anropet körs före det yttres argument och kropp ([expr.call]/8), så
// ändringarna sker en i taget i bestämd ordning, som i separata satser. Det
// inre anropet ärver rätten till sidoeffekt från det yttre; dess argument
// granskas som vanligt.

struct Counter {
  int n = 0;
  int calls = 0;
  // rules: STN-145
  // expect: stone
  Counter& add(int k) {
    n = n + k;
    calls = calls + 1;
    return *this;
  }
  // rules: STN-145
  // expect: stone
  int total() const { return n; }
  // rules: STN-145
  // expect: stone
  int bump() {
    calls = calls + 1;
    return calls;
  }
  // rules: STN-145
  // expect: stone
  Counter& link(Counter& other) {
    other.n = other.n + n;
    return *this;
  }
};

struct Holder {
  Counter c;
  // rules: STN-145, STN-76
  // expect: stone
  Counter& inner() { return c; }
};

// rules: STN-145
// expect: stone
int chain() {
  Counter c;
  c.add(1).add(2).add(3);
  return c.total() * 10 + c.calls;
}

// Det yttre argumentet läser objektet efter det inre anropet.
// rules: STN-145
// expect: stone
int chain_reads_after() {
  Counter c;
  c.add(4).add(c.total());
  return c.total();
}

// rules: STN-145
// expect: stone
int chain_in_initializer() {
  Counter c;
  const int t = c.add(1).add(2).total();
  return t;
}

// Ett annat objekt genom en T&-parameter i en länk.
// rules: STN-145
// expect: stone
int chain_links(Counter& other) {
  Counter c;
  c.add(2).link(other).add(1);
  return c.total() + other.total();
}

// Objektet i länken är samma som T&-argumentet.
// rules: STN-145, STN-62
// expect: not-stone: may be the same object
int chain_links_itself() {
  Counter c;
  c.add(2).link(c);
  return c.total();
}

// Argumentet till det inre anropet har en egen sidoeffekt.
// rules: STN-145
// expect: not-stone: side effect inside expression: call to 'Counter::bump' modifies its arguments
int chain_effect_in_argument() {
  Counter c;
  c.add(c.bump()).add(1);
  return c.total();
}

// Kedjan i ett deluttryck: inget anrop har rätt till sidoeffekt.
// rules: STN-145
// expect: not-stone: side effect inside expression: call to 'Counter::add' modifies its arguments
int chain_in_subexpression() {
  Counter c;
  return 1 + c.add(1).add(2).total();
}

// inner() returnerar en referens till ett fält, inte *this.
// rules: STN-145
// expect: not-stone: side effect inside expression
int member_ref_chain() {
  Holder h;
  h.inner().add(1).add(2);
  return h.c.total();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"chain", [] { return chain() == 63 ? 0 : 1; }},
               {"chain_reads_after", [] { return chain_reads_after() == 8 ? 0 : 1; }},
               {"chain_in_initializer", [] { return chain_in_initializer() == 3 ? 0 : 1; }},
               {"chain_links", [] { Counter o; o.n = 5; return chain_links(o) == 10 ? 0 : 1; }},
               {"chain_links_itself", [] { return chain_links_itself() == 4 ? 0 : 1; }},
               {"chain_effect_in_argument", [] { return chain_effect_in_argument() == 2 ? 0 : 1; }},
               {"chain_in_subexpression", [] { return chain_in_subexpression() == 4 ? 0 : 1; }},
               {"member_ref_chain", [] { return member_ref_chain() == 3 ? 0 : 1; }})
#endif
