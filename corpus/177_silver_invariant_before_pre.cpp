// pork-args: --silver
//
// Typinvarianten för en parameter antas före förvillkoret (SLV-19): ett
// förvillkor som anropar en metod på parametern förutsätter att objektet
// uppfyller sin invariant, och metoden kontrollerar den vid inträdet.

#include <pork/annotations.hpp>

class Counter {
 public:
  // rules: SLV-19
  // expect: silver
  [[nodiscard]] int left() const { return left_; }
  // rules: SLV-19
  // expect: silver
  [[nodiscard]] bool running() const { return left_ > 0; }
  // rules: SLV-19
  // expect: silver
  void tick() {
    if (left_ > 0) --left_;
  }

 private:
  int left_{0};

 public:
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(left_ >= 0 && left_ <= 10);
};

// Förvillkoret och eftervillkoret anropar running() och left() på c.
// rules: SLV-19
// expect: silver
void run_some(Counter& c) {
  PORK_PRE(c.running() || c.left() == 0);
  PORK_POST(void, c.running() || c.left() == 0);
  for (int t = 0; t < 3; ++t) c.tick();
}

// Anroparen ser kontraktet.
// rules: SLV-19
// expect: silver
int run_twice(Counter c) {
  run_some(c);
  run_some(c);
  return c.left();
}
