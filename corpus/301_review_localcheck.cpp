// Fel från granskningen av LocalCheck 2026-12-04 (L1–L3): falskt stone.
#include <cstddef>
#include <string>

struct WithArray {
  int a[2];
  int b;
};
struct Chars {
  char s[4];
  int b;
};
int counter = 0;

// --- L1: initierarna efter ett arrayfält granskas (STN-75) -------------------

// rules: STN-75
// expect: not-stone: uses variable 'counter' with static storage
int after_array_field() {
  WithArray s{{1, 2}, counter};
  return s.b;
}

// STN-20, andra stycket: x är en lokal skalär och står en gång i uttrycket.
// rules: STN-75, STN-20
// expect: stone
int side_effect_after_array_field(int x) {
  WithArray s{{1, 2}, x++};
  return s.b + x;
}

// rules: STN-75
// expect: not-stone: uses variable 'counter' with static storage
int after_char_array_field() {
  Chars n{"abc", counter};
  return n.b;
}

// rules: STN-75
// expect: stone
int array_field_then_value(int x) {
  WithArray s{{1, 2}, x};
  return s.b;
}

// --- L2: explicit kast till T&& (STN-163) -------------------------------------

struct P {
  std::string s;
};

// rules: STN-163
// expect: not-stone: cast to an rvalue reference (use std::move, STN-57)
std::size_t cast_move(P p) {
  P q = static_cast<P&&>(p);
  return q.s.size() + p.s.size();
}

// rules: STN-163
// expect: not-stone: cast to an rvalue reference (use std::move, STN-57)
std::size_t cast_move_assign(P p, P q) {
  q = static_cast<P&&>(p);
  return q.s.size() + p.s.size();
}

// --- L3: C++23 static operator() (STN-164) ------------------------------------

struct Setter {
  // rules: STN-164
  // expect: stone
  static int operator()(int& a, int b) {
    a = b;
    return 0;
  }
};

// rules: STN-164
// expect: not-stone: side effect inside expression: call to lambda 'g' modifies its arguments
int static_call_operator(int x) {
  auto g = [&x] {
    Setter c{};
    c(x, 1);
    return 0;
  };
  int r = g() + x;
  return r;
}

// rules: STN-164
// expect: stone
int static_call_operator_alone(int x) {
  Setter c{};
  c(x, 1);
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"array_field_then_value", [] { return array_field_then_value(3) == 3 ? 0 : 1; }},
    {"Setter::operator()", [] { int a = 0; Setter::operator()(a, 4); return a == 4 ? 0 : 1; }},
    {"static_call_operator_alone", [] { return static_call_operator_alone(0) == 1 ? 0 : 1; }})
#endif
