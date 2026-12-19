// pork-args: --silver
//
// The object expression of a static member is evaluated, although the
// member does not use it ([expr.ref]): its errors are found. Through a
// variable or the class name there is nothing to evaluate.

struct Unit {
  int k;
  static constexpr int n = 1;
  // rules: SLV-2
  // expect: silver
  static int one() { return 1; }
};

// rules: SLV-2, SLV-6
// expect: stone: not silver: division by zero
int static_field_object(int x) { return Unit{10 / x}.n; }

// rules: SLV-2, SLV-6
// expect: stone: not silver: division by zero
int static_method_object(int x) { return Unit{10 / x}.one(); }

// rules: SLV-2
// expect: silver
int static_by_name() { return Unit::one() + Unit::n; }

// rules: SLV-2
// expect: silver
int static_through_variable(Unit u) { return u.one() + u.n; }
