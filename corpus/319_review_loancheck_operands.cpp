// Lånemodellens operander vid operatoranrop (granskning av LoanCheck
// 2026-12-04, del 1: LC1–LC3).
#include <functional>
#include <optional>
#include <vector>

// LC3 / STN-164: statisk operator() som fri funktion; alias mellan argumenten
// ses bara av lånemodellen.
struct T {
  // rules: STN-164
  // expect: stone
  static void operator()(int& a, int& b) { a = b + 1; }
};
// rules: STN-164
// expect: not-stone: loans: operands 'x' and 'x' of the call to 'T::operator()' may be the same object
// loans: rejected: operands 'x' and 'x' of the call to 'T::operator()' may be the same object
void twice(int& x) {
  T t{};
  t(x, x);
}
// rules: STN-164
// expect: stone
// loans: ok
void distinct(int& x, int& y) {
  T t{};
  t(x, y);
}

// LC1: en explicit objektparameter förskjuter inte argumenten.
struct E {
  // rules: STN-164
  // expect: not-stone: explicit object member function (not supported yet)
  void operator()(this E& self, std::optional<int>& o) { o.reset(); }
};
// rules: STN-164
// expect: not-stone
// loans: rejected: changes 'o' while 'r' borrows 'o[*]'
int explicit_obj(std::optional<int> o) {
  E e{};
  int& r = *o;
  e(o);
  return r;
}

// LC2: en statisk std-jämförare får samma krav som en fri std-funktion.
// rules: STN-77
// expect: not-stone
// loans: rejected: have no roles in summaries/std.txt
bool eq_ranges(const std::vector<int>& v, const std::vector<int>& w) {
  return std::ranges::equal_to{}(v.begin(), w.end());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"distinct", [] { int x = 1, y = 2; distinct(x, y); return x == 3 ? 0 : 1; }})
#endif
