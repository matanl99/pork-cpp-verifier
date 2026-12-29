// std-trust: builtin
// A const object of a captureless lambda's closure type with constant
// initialization is a constant (STN-22), as a constexpr one is. Its body is
// checked where it is called.
#include <iostream>

const auto triple = [](int x) { return 3 * x; };
static const auto halve = [](int x) { return x / 2; };
const auto widen = [](auto x) { return x + x; };
const auto report = [](int x) {
  std::cout << x << '\n';
  return x;
};

// rules: STN-22
// expect: stone
int tripled(int v) { return triple(v); }

// rules: STN-22
// expect: stone
int halved(int v) { return halve(v); }

// rules: STN-22
// expect: stone
long widened(long v) { return widen(v); }

// rules: STN-22
// expect: stone: assuming output std::cout
int reported(int v) { return report(v); }

// rules: STN-22
// expect: stone
int copied(int v) {
  auto local = triple;
  return local(v);
}

// --- Rejected ---

int total = 0;
const auto adds_total = [](int x) { return x + total; };

// The body reads a mutable global.
// rules: STN-22
// expect: not-stone: in the lambda: uses variable 'total' with static storage
int with_total(int v) { return adds_total(v); }

// rules: STN-22
// expect: stone
int start_value() { return 5; }
const int start = start_value();
const auto adds_start = [](int x) { return x + start; };

// The body reads a dynamically initialised global.
// rules: STN-22
// expect: not-stone: in the lambda: uses variable 'start' with static storage
int with_start(int v) { return adds_start(v); }

// Not const: the object may be assigned.
auto reassignable = [](int x) { return x - 1; };

// rules: STN-22
// expect: not-stone: uses variable 'reassignable' with static storage
int lowered(int v) { return reassignable(v); }

// A reference to the closure is a variable with static storage.
const auto& triple_ref = triple;

// rules: STN-22
// expect: not-stone: uses variable 'triple_ref' with static storage
int through_ref(int v) { return triple_ref(v); }

// A pointer to the closure too.
const auto* triple_ptr = &triple;

// rules: STN-22
// expect: not-stone: uses variable 'triple_ptr' with static storage
int through_ptr(int v) { return (*triple_ptr)(v); }
