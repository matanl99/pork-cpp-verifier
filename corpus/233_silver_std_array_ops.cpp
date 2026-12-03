// pork-args: --silver
//
// SLV-44: ==, !=, ordning, std::get, std::swap och elementkonstruktorer för
// std::array. Bevisen hänger på modellen: ett fel i jämförelsen eller bytet
// ger en division med noll.

#include <array>
#include <utility>

// rules: SLV-44
// expect: silver: assuming
int equal_copy(const std::array<int, 3>& a) {
  std::array<int, 3> b = a;
  return b == a ? 1 : 10 / (a[0] - a[0]);
}

// rules: SLV-44
// expect: silver: assuming
int differ_last(std::array<int, 3> a) {
  if (a[2] > 1000) return 0;
  std::array<int, 3> b = a;
  b[2] = a[2] + 1;
  return b != a ? 1 : 10 / (a[0] - a[0]);
}

// Första elementet avgör, även när det andra pekar åt andra hållet.
// rules: SLV-44
// expect: silver: assuming
int order_first(std::array<int, 2> a) {
  if (a[0] > 100 || a[0] < -100 || a[1] > 100 || a[1] < -100) return 0;
  std::array<int, 2> b{a[0] + 1, a[1] - 1};
  return a < b && b >= a ? 1 : 10 / (a[0] - a[0]);
}

// rules: SLV-44
// expect: stone: not silver: division by zero
int order_second(std::array<int, 2> a) {
  std::array<int, 2> b{a[0], 0};
  return a < b ? 1 : 10 / (a[0] - a[0]);
}

// rules: SLV-44
// expect: silver: assuming
int get_set(std::array<int, 3> a) {
  std::get<2>(a) = 5;
  return 10 / (std::get<2>(a) - 4);
}

// rules: SLV-44
// expect: silver: assuming
int swapped(std::array<int, 2> a, std::array<int, 2> b) {
  a[0] = 1;
  b[0] = 2;
  std::swap(a, b);
  return 10 / (a[0] - 1);
}

// rules: SLV-44
// expect: stone: not silver: division by zero
int member_swapped(std::array<int, 2> a, std::array<int, 2> b) {
  a[0] = 1;
  b[0] = 2;
  a.swap(b);
  return 10 / (b[0] - 1);
}

struct Counter {
  int n;
  // rules: SLV-44
  // expect: silver
  Counter() : n(1) {}
};

// rules: SLV-44
// expect: silver: assuming
int built_each() {
  std::array<Counter, 3> a;
  Counter c[2];
  return 10 / (a[2].n + c[1].n - 1);
}

// rules: SLV-44
// expect: stone: not silver: division by zero
int built_each_bad() {
  std::array<Counter, 3> a;
  return 10 / (a[2].n - 1);
}

// Flyttal: partial_ordering (SLV-78, korpus 268).
// rules: SLV-44, SLV-78
// expect: silver: assuming
bool order_double(const std::array<double, 2>& a, const std::array<double, 2>& b) { return a < b; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"equal_copy", [] { return equal_copy({1, 2, 3}) == 1 ? 0 : 1; }},
    {"differ_last", [] { return differ_last({1, 2, 3}) == 1 ? 0 : 1; }},
    {"order_first", [] { return order_first({1, 2}) == 1 ? 0 : 1; }},
    {"order_second", [] { return order_second({1, 2}); }},
    {"get_set", [] { return get_set({1, 2, 3}) == 10 ? 0 : 1; }},
    {"swapped", [] { return swapped({0, 0}, {0, 0}) == 10 ? 0 : 1; }},
    {"member_swapped", [] { return member_swapped({0, 0}, {0, 0}); }},
    {"built_each", [] { return built_each() == 10 ? 0 : 1; }},
    {"built_each_bad", [] { return built_each_bad(); }},
    {"order_double", [] { return order_double({1.0, 2.0}, {1.0, 3.0}) ? 0 : 1; }})
#endif
