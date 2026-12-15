// pork-args: --silver
//
// STN-158: a local object whose reference field refers to a local of the
// function. Silver translates the field as a pointer to that local, so a
// write through it is a write of the local: the overflow and the division by
// zero below happen only because the field refers to t.
// std-trust: builtin

#include <climits>

class Counter {
 public:
  // rules: STN-158
  // expect: silver
  explicit Counter(int& total) : total_(total) {}
  // rules: STN-158
  // expect: stone: not silver: arithmetic overflow on signed +
  void inc() { total_ += 1; }
  // rules: STN-158
  // expect: silver
  void add_small(int x) {
    if (x > 0 && x <= 100 && total_ >= 0 && total_ < 1000) total_ += x;
  }

 private:
  int& total_;
};

// rules: STN-158, SLV-36
// expect: stone: not silver: arithmetic overflow on signed +
int inc_at_max(int t) {
  Counter c(t);
  t = INT_MAX;
  c.inc();
  return t;
}

// rules: STN-158, SLV-36
// expect: silver
int inc_from_five(int t) {
  Counter c(t);
  t = 5;
  c.inc();
  return t;
}

// t is 6 after the call, through the field.
// rules: STN-158, SLV-36
// expect: stone: not silver: division by zero
int divide_after_inc(int t) {
  Counter c(t);
  t = 5;
  c.inc();
  return 100 / (t - 6);
}

// rules: STN-158, SLV-36
// expect: silver
int sum_small(int a, int b) {
  int t = 0;
  Counter c(t);
  c.add_small(a);
  c.add_small(b);
  return t;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"Counter::Counter", [] { int t = 0; Counter c(t); c.inc(); return t == 1 ? 0 : 1; }},
               {"Counter::add_small", [] { int t = 1; Counter c(t); c.add_small(2); return t == 3 ? 0 : 1; }},
               {"inc_from_five", [] { return inc_from_five(0) == 6 ? 0 : 1; }},
               {"sum_small", [] { return sum_small(2, 3) == 5 ? 0 : 1; }},
               {"inc_at_max", [] { return inc_at_max(0) == 0 ? 0 : 1; }},
               {"divide_after_inc", [] { return divide_after_inc(0) == 0 ? 0 : 1; }})
#endif
