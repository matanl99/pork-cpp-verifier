// SLV-199: a lambda called through an empty closure made from its type
// (`decltype(f){}(x)`, `F{}(x)` in a template) is a call of the lambda's
// function with the arguments alone; its body is proved as at any call.
// Another closure object is refused with a reason.
// pork-args: --silver
#include <pork/annotations.hpp>

// rules: SLV-199
// expect: silver
int halves(int x) {
  auto f = [](int y) { return y / 2; };
  return f(x) + decltype(f){}(4);
}

// rules: SLV-199
// expect: silver
template <class F> int apply_made(int x) { return F{}(x); }

// rules: SLV-199
// expect: silver
int through_template(int x) {
  auto f = [](int y) { return y / 2; };
  return apply_made<decltype(f)>(x);
}

// The body is still proved: 100 / y divides by zero for y == 0.
// rules: SLV-199
// expect: stone: not silver (error): division by zero
int divides(int x) {
  auto f = [](int y) { return 100 / y; };
  return decltype(f){}(x);
}

// rules: SLV-199
// expect: stone: not silver (not supported yet): Silver does not handle call of a lambda through a closure object other than the lambda expression
int member_closure(int x) {
  struct Box {
    decltype([](int y) { return y; }) f;
  };
  Box b{};
  return b.f(x);
}
