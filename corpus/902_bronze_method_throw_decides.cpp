// Whether a method throws is decided by the fields it reads for that, not
// by the whole object (BRZ-2).

// std-trust: builtin
#include <pork/annotations.hpp>
#include <stdexcept>

struct Checked {
  int v;
  // rules: BRZ-2
  // expect: stone: assuming throws std::out_of_range
  explicit Checked(const int& x) : v(x) {
    if (x < 0) throw std::out_of_range("negative");
  }
};

struct Slip {
  int amount;
  Checked rate;
};

struct Calc {
  int rate_;
  int other_;

  // rules: BRZ-2
  // expect: bronze: assuming throws std::out_of_range
  Slip make(int a) const {
    PORK_DEPENDS_RESULT(a, rate_);
    return {.amount = a + rate_, .rate = Checked{0}};
  }

  // make throws only for its constant argument: calc depends on a and
  // rate_, not on other_.
  // rules: BRZ-2
  // expect: bronze: assuming throws std::out_of_range
  Slip calc(int a) const {
    PORK_DEPENDS_RESULT(a, rate_);
    return make(a);
  }

  // rules: BRZ-2
  // expect: stone: assuming throws std::out_of_range
  Slip throws_on_other(int a) const {
    if (other_ < 0) throw std::out_of_range("other");
    return {.amount = a + rate_, .rate = Checked{0}};
  }

  // Whether there is a result depends on other_.
  // rules: BRZ-2
  // expect: stone: not bronze: the result depends on this.other_, which PORK_DEPENDS does not allow
  // expect-violation
  Slip calc_other(int a) const {
    PORK_DEPENDS_RESULT(a, rate_);
    return throws_on_other(a);
  }
};
