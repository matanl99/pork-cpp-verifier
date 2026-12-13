// pork-args: --silver
//
// The prover names the value that a call returns by the C name of the called
// function. A finding says the C++ call instead: `zero_of(...)`.

namespace callnames {

// rules: SLV-107
// expect: silver
int zero_of(int x) {
  if (x > 3) return 0;
  return 1;
}

// rules: SLV-107
// expect: stone: not silver: division by zero in 100 / callnames::zero_of(...) at 598_silver_call_names.cpp:19
// expect[esbmc]: stone: not silver: division by zero at 598_silver_call_names.cpp:19
int share(int x) {
  return 100 / zero_of(x);
}

struct Gauge {
  int level;
  // rules: SLV-107
  // expect: silver
  int step() const { return level > 3 ? 0 : 1; }
};

// rules: SLV-107
// expect: stone: not silver: division by zero in 100 / callnames::Gauge::step(...) at 598_silver_call_names.cpp:33
// expect[esbmc]: stone: not silver: division by zero at 598_silver_call_names.cpp:33
int per_step(const Gauge& g) {
  return 100 / g.step();
}

// rules: SLV-107
// expect: silver
int top(int x) {
  if (x > 3) return 2147483647;
  return 1;
}

// rules: SLV-107
// expect: stone: not silver: arithmetic overflow on signed + in callnames::top(...) + 1 at 598_silver_call_names.cpp:47
// expect[esbmc]: stone: not silver: arithmetic overflow on signed + at 598_silver_call_names.cpp:47
int above_top(int x) {
  return top(x) + 1;
}

}  // namespace callnames
