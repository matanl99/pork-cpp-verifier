// STN-21, STN-199: a call of a std::function inside a larger expression.
// The call operator is const, but it runs whatever was converted to the
// std::function, so it counts as a call that may have a side effect. As the
// only such call in a condition, a return value or an initializer it may
// stand inside `!`, a comparison or arithmetic, next to locals that nothing
// borrows. A second call, or an operand the call may reach, is rejected.
// The cases that are rejected use signatures of their own, since a call
// dispatches to every callable converted to a std::function of its signature.
// std-trust: builtin
#include <functional>

// --- accepted: std::function<bool()> and std::function<int(int)> -----------

// rules: STN-21, STN-199
// expect: stone: assuming dispatch std::function::operator()
bool run(const std::function<bool()>& action) {
  if (!action()) return false;
  return true;
}

// rules: STN-21, STN-199
// expect: stone: assuming dispatch std::function::operator()
bool failed(const std::function<bool()>& action) { return action() == false; }

// rules: STN-21, STN-199
// expect: stone: assuming dispatch std::function::operator()
int shifted(const std::function<int(int)>& f, int n, int k) {
  int r = f(n) + k;
  return r;
}

// rules: STN-21, STN-199
// expect: stone: assuming dispatch std::function::operator()
bool test_run() {
  return run([]() { return true; }) && !failed([]() { return false; });
}

// rules: STN-21, STN-199
// expect: stone: assuming dispatch std::function::operator()
int test_shifted() { return shifted([](int x) { return x * 2; }, 3, 4); }

// --- rejected ---------------------------------------------------------------

// Two calls with a side effect in one expression.
// rules: STN-21, STN-199
// expect: not-stone: side effect inside expression: call to 'std::function<long ()>::operator()' reaches a port (two calls with side effects in one expression: 'std::function<long ()>::operator()' and 'std::function<long ()>::operator()') [HLP-EFFECT-1]
long both(const std::function<long()>& f, const std::function<long()>& g) { return f() + g(); }

// A reference parameter next to the call: the callable may change it.
// rules: STN-21, STN-199
// expect: not-stone: side effect inside expression: call to 'std::function<short ()>::operator()' reaches a port (the expression also reads 'r', which 'std::function<short ()>::operator()' may change) [HLP-EFFECT-1]
int with_ref(const std::function<short()>& f, const int& r) { return f() + r; }

// A local that the callable borrows, read next to the call.
// rules: STN-21
// expect: stone
void bump(int& v) { v = v + 1; }
// rules: STN-21, STN-199
// expect: not-stone: side effect inside expression: call to lambda 'f' modifies its arguments (the expression also reads 'x', which 'std::function<int ()>::operator()' may change) [HLP-EFFECT-1]
int borrowed() {
  int x = 0;
  std::function<int()> f = [&x]() {
    bump(x);
    return 1;
  };
  return !f() + x;
}
