// STN-40: a static lambda (C++23 `static` call operator) captures nothing
// and has no state between calls: it is not a mutable lambda, and is
// judged as the same lambda without `static`. Silver translates its calls.
// pork-args: --silver
#include <pork/annotations.hpp>

// rules: STN-40
// expect: silver
int halves(int x) {
  auto f = [](int y) static { return y / 2; };
  return f(x) + decltype(f){}(4);
}

// rules: STN-40
// expect: silver
int at_once(int x) {
  return [](int y) static { return y / 2; }(x);
}

// The body is proved: 100 / y divides by zero for y == 0.
// rules: STN-40
// expect: stone: not silver (error): division by zero
int divides(int x) {
  auto f = [](int y) static { return 100 / y; };
  return decltype(f){}(x);
}

// A mutable lambda keeps its state between calls.
// rules: STN-40
// expect: not-stone: mutable lambda (state between calls)
int counts(int x) {
  auto f = [x]() mutable { return ++x; };
  return f();
}
