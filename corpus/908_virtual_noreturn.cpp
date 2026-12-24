#include <stdexcept>
#include <cstdlib>
struct Stop {
  [[noreturn]] virtual void fail() = 0;
  // rules: STN-113
  // expect: stone
  virtual ~Stop() = default;
};
struct Quiet : Stop {
  // rules: STN-113
  // expect: not-stone: overrides a [[noreturn]] function but may return
  void fail() override {}
};
// rules: STN-113
// expect: not-stone: dispatches to non-stone
int checked(Stop& s, int x) { s.fail(); return x; }
// rules: STN-113
// expect: not-stone: dispatches to non-stone
int falls(Stop& s, int x) { if (x > 0) return 1; s.fail(); }
// rules: STN-113
// expect: not-stone: calls non-stone
int use(int x) { Quiet q; int a = checked(q, x); int b = falls(q, x); return a - b; }

struct Concrete {
  // rules: STN-113
  // expect: stone: assuming std::abort
  [[noreturn]] virtual void fail() { std::abort(); }
  // rules: STN-113
  // expect: stone
  virtual ~Concrete() = default;
};
struct Middle : Concrete {
  // rules: STN-113
  // expect: stone: assuming std::abort
  void fail() override { std::abort(); }
};
struct Leaf : Middle {
  // rules: STN-113
  // expect: not-stone: overrides a [[noreturn]] function but may return
  void fail() override {}
};
struct Throwing : Stop {
  // rules: STN-113, STN-83
  // expect: stone: assuming
  void fail() override { throw std::runtime_error("stop"); }
};
