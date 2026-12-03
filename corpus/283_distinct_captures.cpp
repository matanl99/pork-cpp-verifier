// STN-155: i en lambdakropp är två referensfångster olika objekt när de
// fångar olika variabler som inte är referenser, eller en referensparameter
// och en lokal i dess egen funktion.
#include <algorithm>
#include <array>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-155
// expect: stone: assuming
void swap_into_array(std::array<int, 3> s, int out) {
  auto f = [&]() { std::swap(s[0], out); };
  f();
}

// v är en referensparameter, s en lokal skapad efter anropet.
// rules: STN-155, STN-154
// expect: stone: assuming
int nested_sum(const std::vector<int>& v) {
  int s = 0;
  auto f = [&]() { std::for_each(v.begin(), v.end(), [&s](int x) { s += x; }); };
  f();
  return s;
}

// rules: STN-155
// expect: stone: assuming
int ref_and_local(int& a) {
  int t = 1;
  auto h = [&a, &t]() { std::swap(a, t); };
  h();
  return t;
}

// --- avvisas ------------------------------------------------------------------

// Två referensparametrar kan vara samma objekt.
// rules: STN-155
// expect: not-stone: loans: lambda at line 42: operands 'a' and 'b' of the call to 'std::swap' may be the same object
void two_refs(int& a, int& b) {
  auto h = [&a, &b]() { std::swap(a, b); };
  h();
}

// x är en parameter till den yttre lambdan, som kan anropas med s.
// rules: STN-155
// expect: not-stone: operands 's' and 'x' of the call to 'std::swap' may be the same object
int outer_lambda_param(int k) {
  int s = 0, t = 0;
  auto g = [&s](int& x) {
    auto h = [&s, &x]() { std::swap(s, x); };
    h();
  };
  g(t);
  return s + t + k;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"swap_into_array", [] { swap_into_array({1, 2, 3}, 4); return 0; }},
               {"nested_sum", [] { return nested_sum({1, 2}) == 3 ? 0 : 1; }},
               {"ref_and_local", [] { int a = 5; return ref_and_local(a) == 5 && a == 1 ? 0 : 1; }},
               {"two_refs", [] { int a = 1, b = 2; two_refs(a, b); return a == 2 ? 0 : 1; }},
               {"outer_lambda_param", [] { return outer_lambda_param(1) == 1 ? 0 : 1; }})
#endif
