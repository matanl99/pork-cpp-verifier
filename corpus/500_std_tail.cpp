// the rest of the std tail in the built-in trust (STN-23): the
// constants behind INFINITY and NAN, the conversions between comparison
// categories, <bit>, compile-time values, std::apply, heap and min/max
// niebloids, the special math functions and std::unreachable. The special
// math functions throw std::domain_error outside their domain (an assumption
// Silver proves, 501), and std::unreachable is Silver's to prove unreached.
// std-trust: builtin
#include <algorithm>
#include <bit>
#include <cmath>
#include <compare>
#include <tuple>
#include <utility>
#include <vector>

// rules: STN-23
// expect: stone: assuming __builtin_huge_val
double ceiling_value() { return HUGE_VAL; }

// rules: STN-23
// expect: stone: assuming __builtin_nan
bool missing_is_nan() { return std::isnan(NAN); }

// rules: STN-23
// expect: stone: assuming
bool before(double lhs, double rhs) {
  const std::partial_ordering o = lhs <=> rhs;
  return o < 0;
}

// rules: STN-23
// expect: stone: assuming std::bit_width, std::rotl
unsigned spin(unsigned word) { return std::rotl(word, 3) ^ static_cast<unsigned>(std::bit_width(word)); }

// rules: STN-23
// expect: stone: assuming
std::size_t pack_length() { return std::index_sequence_for<int, char, bool>::size(); }

// rules: STN-23, STN-83
// expect: stone: throws std::domain_error
double neumann_at(double where) { return std::cyl_neumann(1.0, where); }

// rules: STN-23, STN-83
// expect: stone: throws std::domain_error
float legendre_at(unsigned degree, float where) { return std::legendref(degree, where); }

// rules: STN-23
// expect: stone: assuming std::apply
int product_of(const std::tuple<int, int>& pair_of) {
  return std::apply([](int first, int second) { return first * second; }, pair_of);
}

// rules: STN-23
// expect: stone: assuming std::ranges::make_heap, std::ranges::pop_heap
int take_largest(std::vector<int>& pile) {
  if (pile.empty()) return 0;
  std::ranges::make_heap(pile);
  std::ranges::pop_heap(pile);
  int top = pile.back();
  pile.pop_back();
  return top;
}

// rules: STN-23
// expect: stone: assuming std::unreachable
int parity_name(int n) {
  switch (n % 2) {
    case 0: return 0;
    case 1: case -1: return 1;
  }
  std::unreachable();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"ceiling_value", [] { return std::isinf(ceiling_value()) ? 0 : 1; }},
               {"missing_is_nan", [] { return missing_is_nan() ? 0 : 1; }},
               {"before", [] { return before(1.0, 2.0) && !before(2.0, 1.0) ? 0 : 1; }},
               {"spin", [] { return spin(1) == 9 ? 0 : 1; }},
               {"pack_length", [] { return pack_length() == 3 ? 0 : 1; }},
               {"neumann_at", [] { return neumann_at(1.0) < 0.0 ? 0 : 1; }},
               {"legendre_at", [] { return legendre_at(1, 0.5f) == 0.5f ? 0 : 1; }},
               {"product_of", [] { return product_of({3, 4}) == 12 ? 0 : 1; }},
               {"take_largest", [] { std::vector<int> v{2, 9, 4}; std::vector<int> e; return take_largest(v) == 9 && v.size() == 2 && take_largest(e) == 0 ? 0 : 1; }},
               {"parity_name", [] { return parity_name(4) == 0 && parity_name(-3) == 1 ? 0 : 1; }})
#endif
