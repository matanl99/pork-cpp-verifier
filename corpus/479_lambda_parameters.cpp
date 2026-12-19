// STN-79: lambdas passed to a user function template, and lambdas
// returned by value. A lambda that captures only values is a value type; one
// that captures by reference may be passed to a parameter of its closure
// type, whose function can only call it. The captures count as arguments of
// that call.
// std-trust: builtin
#include <vector>

template <typename F>
// rules: STN-79
// expect: stone
int apply_once(F f, int x) {
  return f(x);
}

template <typename F>
// rules: STN-79
// expect: stone: assuming
int apply_to_size(F f, int x) {
  return f(x);
}

template <typename F>
// rules: STN-79
// expect: not-stone: in the lambda
int apply_counted(F f, int x) {
  return f(x);
}

template <typename F>
// rules: STN-79
// expect: stone: assuming
void visit_scores(const std::vector<int>& scores, F&& f) {
  for (const int s : scores) f(s);
}

// rules: STN-79
// expect: stone
int doubled(int a) {
  return apply_once([](int y) { return y * 2; }, a);
}

// rules: STN-79
// expect: stone
int scaled(int a) {
  const int factor = 3;
  return apply_once([factor](int y) { return y * factor; }, a);
}

// rules: STN-79
// expect: stone: assuming
int total(const std::vector<int>& scores) {
  int sum = 0;
  visit_scores(scores, [&sum](int s) { sum += s; });
  return sum;
}

// rules: STN-79
// expect: stone
auto offset_by(int n) {
  return [n](int x) { return x + n; };
}

// rules: STN-79
// expect: stone
int shifted(int a) {
  const auto f = offset_by(4);
  return f(a);
}

// rules: STN-79
// expect: stone: assuming
int sized_after(int extra) {
  std::vector<int> w{1, 2};
  return apply_to_size([&w](int y) { return static_cast<int>(w.size()) + y; }, extra);
}

// Counter cases.

// A reference capture of a local in a returned lambda dangles.
// rules: STN-79, STN-225
// expect: not-stone: loans: returns a loan of 'n', which does not outlive the function
auto dangling_adder() {
  int n = 3;
  return [&n](int x) { return x + n; };
}

int g_calls = 0;

// rules: STN-79
// expect: not-stone: calls non-stone
int counted(int a) {
  return apply_counted([](int y) { ++g_calls; return y; }, a);
}

// The lambda grows the vector the function iterates.
// rules: STN-79
// expect: not-stone: lambda argument writes 'scores', captured by reference
void grow_while_visiting() {
  std::vector<int> scores{1, 2};
  visit_scores(scores, [&scores](int) { scores.push_back(0); });
}

// What the lambda changes through its capture ends a loan at the caller.
// rules: STN-62
// expect: not-stone: loans: changes 'w' while 'it' borrows 'w[*]'
int stale_after_call() {
  std::vector<int> w{1};
  auto it = w.begin();
  apply_to_size([&w](int y) { w.push_back(y); return 0; }, 1);
  return *it;
}

template <typename F>
// rules: STN-79
// expect: not-stone: return type
F hand_back(F f) {
  return f;
}

// rules: STN-79, STN-225
// expect: not-stone: expression of type
auto escaped() {
  int n = 0;
  return hand_back([&n](int y) { return n + y; });
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"doubled", [] { return doubled(4) == 8 ? 0 : 1; }},
               {"total", [] { return total({1, 2, 3}) == 6 ? 0 : 1; }},
               {"shifted", [] { return shifted(1) == 5 ? 0 : 1; }},
               {"sized_after", [] { return sized_after(1) == 3 ? 0 : 1; }});
#endif
