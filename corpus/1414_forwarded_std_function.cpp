// std-trust: builtin
// STN-199 and STN-200. Passing a function object on and reading it
// afterwards uses the wrapper's API, with callback loans checked at
// the call that supplies the target.
#include <functional>

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
static int call_wrapped(const std::function<int(int)>& f, int x) { return f(x); }

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
static int forward_value(std::function<int(int)> f, int x) {
  int result = call_wrapped(f, x);
  return result + (f ? 1 : 0);
}

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
static int call_again(std::function<int(int)> f, int x) {
  int result = call_wrapped(f, x);
  if (f) result = f(result);
  return result + (f ? 1 : 0);
}

// rules: STN-199
// expect: stone: assuming dispatch std::function::operator()
static int forward_reference(const std::function<int(int)>& f, int x) {
  int result = call_wrapped(f, x);
  return result + (f ? 1 : 0);
}

// rules: STN-200
// expect: stone: assuming
int counts_calls() {
  int count = 0;
  int result = call_again([&count](int x) { ++count; return x; }, 25);
  return result + count;
}

// rules: STN-199
// expect: stone: assuming
int by_reference() { return forward_reference([](int x) { return x; }, 1); }

// rules: STN-199
// expect: stone: assuming
int by_value() { return forward_value([](int x) { return x; }, 1); }

// rules: STN-200
// expect: stone: assuming std::function
static std::function<void(short)> keep_value(std::function<void(short)> f) { return f; }

// rules: STN-200
// expect: not-stone: keeps parameter 1 beyond the call
void keeps_a_loan() {
  int count = 0;
  auto stored = keep_value([&count](short step) { count += step; });
}
