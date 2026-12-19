// STN-203: a local pointer to a function whose targets are known. It is
// given only names of functions of the program, and otherwise only called.
// Each target is a callee: it shall be Stone, and its assumptions are the
// caller's. The signature has only value types, so nothing is lent through
// the call.
#include <stdexcept>

// rules: STN-203
// expect: stone
int add_ten(int x) { return x + 10; }

// rules: STN-203
// expect: stone
int twice(int x) { return x * 2; }

// rules: STN-203
// expect: stone: assuming throws std::invalid_argument
int checked(int x) {
  if (x < 0) throw std::invalid_argument("negative");
  return x;
}

struct Scale {
  // rules: STN-203
  // expect: stone
  static int half(int x) { return x / 2; }
};

// --- accepted --------------------------------------------------------------

// rules: STN-203
// expect: stone
int through_one() {
  int (*p)(int) = add_ten;
  return p(1);
}

// Assigned in a branch: the call may reach either.
// rules: STN-203
// expect: stone
int through_either(bool b) {
  int (*p)(int) = &add_ten;
  if (b) p = twice;
  const int a = (*p)(3);
  return a + p(4);
}

// A target's assumptions are the caller's.
// rules: STN-203
// expect: stone: assuming throws std::invalid_argument
int through_checked(bool b) {
  int (*step)(int) = add_ten;
  if (b) step = &checked;
  return step(2);
}

// rules: STN-203
// expect: stone
int through_static_member() {
  int (*p)(int) = Scale::half;
  return p(8);
}

// --- rejected --------------------------------------------------------------

int counter = 0;

// rules: STN-203
// expect: not-stone: uses variable 'counter' with static storage
int counted(int x) { return x + counter; }

// A target that is not Stone makes the caller not Stone.
// rules: STN-203
// expect: not-stone: calls non-stone 'counted'
int through_counted(bool b) {
  int (*p)(int) = add_ten;
  if (b) p = counted;
  return p(1);
}

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int): 'p' is given something other than the name of a function (STN-203)
int from_null() {
  int (*p)(int) = nullptr;
  return p(1);
}

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int): 'p' is given something other than the name of a function (STN-203)
int from_lambda() {
  int (*p)(int) = [](int x) { return x; };
  return p(1);
}

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int): 'p' is used other than to be called or assigned the name of a function (STN-203)
int copied() {
  int (*p)(int) = add_ten;
  int (*q)(int) = p;
  return q(1);
}

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int): 'p' is used other than to be called or assigned the name of a function (STN-203)
int compared() {
  int (*p)(int) = add_ten;
  return p == twice ? 1 : 0;
}

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int): 'p' is used other than to be called or assigned the name of a function (STN-203)
int captured() {
  int (*p)(int) = add_ten;
  auto f = [&] { return p(1); };
  return f();
}

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int): the assignment to 'p' is used as a value (STN-203)
int chained() {
  int (*p)(int) = add_ten;
  int (*q)(int) = add_ten;
  q = (p = twice);
  return q(1);
}

// rules: STN-203
// expect: stone
int bump(int& r) { return r + 1; }

// rules: STN-203
// expect: not-stone: local variable 'p' has type int (*)(int &) (STN-203: a function pointer with a reference parameter)
int by_reference() {
  int (*p)(int&) = bump;
  int x = 0;
  return p(x);
}

// Two calls through it in one expression: each may have effects.
// rules: STN-203, STN-54
// expect: not-stone: side effect inside expression: call to 'p' (a function pointer, STN-203) reaches a port
int two_calls() {
  int (*p)(int) = add_ten;
  return p(1) + p(2);
}
