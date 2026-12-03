// STN-148: `nullptr` som argument till en std-konstruktor som bygger en
// std-typ (`std::pair<const Item*, unsigned>{nullptr, 1u}`) är en kopia som
// talen: konstruktorns `U&&` binder temporären, men pekarfältet får bara
// värdet, och nullptr bär inga lån. Ett referenselement avvisas som förut.
#include <optional>
#include <tuple>
#include <utility>

struct Item {
  int v;
};

// rules: STN-148
// expect: stone: assuming
unsigned pair_null(const Item& x) {
  std::pair<const Item*, unsigned> pr{nullptr, 1u};
  pr.first = &x;
  return pr.second;
}

// rules: STN-148
// expect: stone: assuming
int tuple_null() {
  std::tuple<const Item*, int> t{nullptr, 2};
  return std::get<1>(t);
}

// Lånet efter tilldelningen följs som vanligt: pr.first pekar på en lokal.
// rules: STN-148
// expect: not-stone: loans
const Item* escapes() {
  Item local{1};
  std::pair<const Item*, unsigned> pr{nullptr, 1u};
  pr.first = &local;
  return pr.first;
}

// rules: STN-148
// expect: not-stone: local variable 'pr' has type std::pair<const int &, int>
int reference_element() {
  std::pair<const int&, int> pr{1, 2};
  return pr.second;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"pair_null", [] { Item x{3}; return pair_null(x) == 1u ? 0 : 1; }},
    {"tuple_null", [] { return tuple_null() == 2 ? 0 : 1; }},
    {"escapes", [] { return escapes() != nullptr ? 0 : 1; }},
    {"reference_element", [] { return reference_element() == 2 ? 0 : 1; }})
#endif
