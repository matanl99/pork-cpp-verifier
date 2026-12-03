// SLV-68: std::span<const T> skapad vid ett anrop ur en ägd array (T[N] eller
// std::array<T, N>) pekar in i arrayen och har storleken N. N större än
// --vector-bound översätts inte: den anropade funktionens bevis antar
// size <= gränsen.
// pork-args: --silver
#include <array>
#include <pork/annotations.hpp>
#include <span>

// rules: SLV-68
// expect: silver: assuming
int head(std::span<const int> s) {
  if (s.empty()) return 0;
  return s[0];
}

// rules: SLV-68
// expect: silver: assuming
int third(std::span<const int> s) {
  PORK_PRE(s.size() >= 3);
  return s[2];
}

// rules: SLV-68
// expect: silver: assuming
long long sum(std::span<const int> s) {
  long long t = 0;
  for (int x : s) t += x;
  return t;
}

// rules: SLV-68
// expect: silver: assuming
int at3(std::span<const int, 3> s) { return s[2]; }

// rules: SLV-68
// expect: silver: assuming
int from_array(const std::array<int, 4>& a) { return head(a); }

// rules: SLV-68
// expect: silver: assuming
int from_carr() {
  const int c[3] = {7, 8, 9};
  return third(c);
}

// Två element: förvillkoret size() >= 3 håller inte.
// rules: SLV-68
// expect: stone: not silver: precondition
int too_short() {
  const int c[2] = {7, 8};
  return third(c);
}

// Värdet syns genom spanen.
// rules: SLV-68
// expect: silver: assuming
long long sums_values() {
  PORK_POST(long long r, r == 6);
  const std::array<int, 3> a{1, 2, 3};
  return sum(a);
}

// rules: SLV-68
// expect: silver: assuming
int fixed_from_carr() {
  const int c[3] = {4, 5, 6};
  return at3(c);
}

struct Table {
  std::array<int, 4> row;
};

// rules: SLV-68
// expect: silver: assuming
int from_field(const Table& t) { return head(t.row); }

// rules: SLV-68
// expect: stone: not silver: cannot translate to C: std::span from an array of 40 elements above --vector-bound
long long from_big(const std::array<int, 40>& a) { return sum(a); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"from_array", [] { std::array<int, 4> a{3, 2, 1, 0}; return from_array(a) == 3 ? 0 : 1; }},
    {"from_carr", [] { return from_carr() == 9 ? 0 : 1; }},
    {"too_short", [] { return too_short() == 0 ? 0 : 1; }},
    {"sums_values", [] { return sums_values() == 6 ? 0 : 1; }},
    {"fixed_from_carr", [] { return fixed_from_carr() == 6 ? 0 : 1; }},
    {"from_field", [] { Table t{{5, 6, 7, 8}}; return from_field(t) == 5 ? 0 : 1; }},
    {"from_big", [] { std::array<int, 40> a{}; return from_big(a) == 0 ? 0 : 1; }})
#endif
