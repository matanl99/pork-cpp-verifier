// STN-264. The targets of this internal wrapper are known even when a
// different translation unit converts a bad callable of the same type.
// std-trust: builtin
#include <functional>

long scaled(long x);

// rules: STN-264
// expect: stone: type std::function
static long known(const std::function<long(long)>& f, long x) {
  return f(x);
}

// rules: STN-264
// expect: stone: assuming
long call_named(long x) { return known(scaled, x); }

// rules: STN-264
// expect: stone: assuming
long call_lambda(long x) { return known([](long n) { return n > 10 ? 10L : n; }, x); }

// rules: STN-199
// expect: not-stone: dispatches to non-stone
long external(const std::function<long(long)>& f, long x) {
  return f(x);
}

// rules: STN-264
// expect: stone: assuming throws std::bad_function_call
static int maybe_empty(const std::function<int(int)>& f, int x) {
  return f(x);
}

// rules: STN-264
// expect: stone: assuming
int call_empty(int x) { return maybe_empty(nullptr, x); }

// rules: STN-264
// expect: stone: assuming
int call_present(int x) { return maybe_empty([](int n) { return n; }, x); }

short bad_target(short x);

// rules: STN-264
// expect: not-stone: calls non-stone 'bad_target'
static short known_bad(const std::function<short(short)>& f, short x) {
  return f(x);
}

// rules: STN-264
// expect: not-stone: calls non-stone
short call_bad(short x) { return known_bad(bad_target, x); }
