// pork-args: --silver
//
// SLV-92: a base without fields adds nothing to the C struct, but its
// constructor may have a precondition and code. Only a trivial or implicit
// default constructor is skipped; any other runs as a base initializer
// (SLV-46), so its precondition is checked.
#include <pork/annotations.hpp>

struct Empty {
  // rules: SLV-92
  // expect: silver
  explicit Empty(int x) { PORK_PRE(x > 0); }
};
struct Child : Empty {
  int n = 0;
  // rules: SLV-92, SLV-46
  // expect: stone: not silver (error): precondition of 'Empty::Empty'
  explicit Child(int x) : Empty(x) { n = x; }
};

// rules: SLV-92, SLV-46
// expect: stone: not silver (error): precondition of 'Empty::Empty'
int base_precondition(int) {
  Child c(-1);
  return c.n;
}

struct Checked : Empty {
  int n = 0;
  // rules: SLV-92, SLV-46
  // expect: silver
  explicit Checked(int x) : Empty(x) {
    PORK_PRE(x > 0);
    n = x;
  }
};

// rules: SLV-92, SLV-46
// expect: silver
int base_precondition_met(int x) {
  PORK_PRE(x > 0 && x < 100);
  Checked c(x);
  return c.n;
}

struct Tag {};
struct Tagged : Tag {
  int n = 0;
  // rules: SLV-92
  // expect: silver
  explicit Tagged(int x) : Tag() { n = x; }
};

// rules: SLV-92
// expect: silver
int trivial_base(int x) {
  Tagged t(x);
  return t.n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"trivial_base", [] { return trivial_base(3) == 3 ? 0 : 1; }})
#endif
