// P-56: ett anrop genom en medlemspekare i ett villkor (`if ((s.*pm)())`)
// får inte krascha lånemodellen, vars tomhetstest letar efter `empty()`
// och liknande: anropet har ingen känd metod. Medlemspekare som parameter
// underkänns som förut; resten av översättningsenheten får sina domar.

struct S {
  // rules: STN-62
  // expect: stone
  bool f() const { return true; }
  // rules: STN-62
  // expect: stone
  int n() const { return 0; }
};

// rules: STN-62
// expect: stone
bool truth(const S& s) { return s.f(); }

// rules: STN-62
// expect: not-stone: parameter 'pm' has type bool (S::*)() const
int via_obj(const S& s, bool (S::*pm)() const) {
  if ((s.*pm)()) return 1;
  return 0;
}

// rules: STN-62
// expect: not-stone: parameter 'pm' has type int (S::*)() const
int via_ptr(const S* p, int (S::*pm)() const) {
  if (p != nullptr && (p->*pm)() == 0) return 1;
  return 0;
}
