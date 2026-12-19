// STN-219: an init capture by copy is a variable the closure owns,
// initialized where the lambda is made.
// std-trust: builtin

#include <string>
#include <utility>
#include <vector>

// rules: STN-219
// expect: stone
int next_ticket(int last) {
  auto issue = [n = last % 1000 + 1] { return n; };
  return issue();
}

// rules: STN-219
// expect: stone
int weighted(int a, int b) {
  auto f = [x = a % 100, y = b % 100](int k) { return x * 2 + y + k % 100; };
  return f(1);
}

// rules: STN-219
// expect: stone: assuming
std::size_t kept(std::vector<int> v) {
  auto f = [w = std::move(v)] { return w.size(); };
  return f();
}

// rules: STN-219
// expect: stone: assuming
std::size_t label_length(const std::string& s) {
  auto f = [t = s + "!"] { return t.size(); };
  return f();
}

// The move in the capture empties the source.
// rules: STN-219, STN-96
// expect: not-stone: 'v' is used after std::move(v)
std::size_t used_after(std::vector<int> v) {
  auto f = [w = std::move(v)] { return w.size(); };
  return f() + v.size();
}

// rules: STN-219, STN-17
// expect: not-stone: local variable 'x' may be read before it is assigned
int unassigned() {
  int x;
  auto f = [y = x] { return y; };
  return f();
}

// rules: STN-219
// expect: not-stone: lambda init capture by reference 'r' (STN-219)
int renamed(int a) {
  int v = a;
  auto f = [&r = v] { return r; };
  return f();
}

// rules: STN-219
// expect: not-stone: lambda init capture 'p' of type const int *
std::size_t pointer(const std::vector<int>& v) {
  auto f = [p = v.data()] { return p == nullptr ? 0u : 1u; };
  return f();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"next_ticket", [] { return next_ticket(41) == 42 ? 0 : 1; }},
               {"weighted", [] { return weighted(3, 4) == 11 ? 0 : 1; }},
               {"kept", [] { return kept({1, 2, 3}) == 3 ? 0 : 1; }},
               {"label_length", [] { return label_length("ab") == 3 ? 0 : 1; }})
#endif
