// En std-konstruktor med forwarding-referenser (`pair(U1&&, U2&&)`) får en
// lokal vy som `std::string_view&`. Bygger konstruktorn en typ av bara
// std-typer kopierar den vyn (det vyn lånar följer med, STN-62) och kan inte
// lagra något i den: argumentet räknas som en läsning (STN-25). Tidigare
// räknades det som ett anrop som kan lagra lån i vyn, bland annat ett lån av
// temporären `1`, och `std::pair<std::string_view, int> p{sv, 1};`
// underkändes med "'p' borrows a temporary" (S39).
// pork-args: --no-warnings
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

struct Plain {
  std::string_view v;
};

// --- godtas -------------------------------------------------------------------

// rules: STN-25, STN-62
// expect: stone: assuming
int pair_view_literal(const std::string& s) {
  std::string_view sv = s;
  std::pair<std::string_view, int> p{sv, 1};
  return p.second + static_cast<int>(p.first.size());
}

// rules: STN-25, STN-62
// expect: stone: assuming
int pair_view_parens(const std::string& s) {
  std::string_view sv = s;
  std::pair<std::string_view, int> p(sv, 1);
  return p.second;
}

// rules: STN-25, STN-62
// expect: stone: assuming
int tuple_view(const std::string& s) {
  std::string_view sv = s;
  std::tuple<std::string_view, int, double> t{sv, 1, 2.0};
  return std::get<1>(t);
}

// rules: STN-25, STN-62
// expect: stone: assuming
int pair_iterator(const std::vector<int>& v) {
  auto it = v.begin();
  std::pair<std::vector<int>::const_iterator, int> p{it, 1};
  return p.first == v.end() ? 0 : *p.first;
}

// rules: STN-25, STN-62
// expect: stone: assuming
int pair_same_view(const std::string& s) {
  std::string_view sv = s;
  std::pair<std::string_view, std::string_view> p{sv, sv};
  return static_cast<int>(p.first.size() + p.second.size());
}

// --- avvisas ------------------------------------------------------------------

// Paret lånar det vyn lånar.
// rules: STN-25, STN-62
// expect: not-stone: loans: changes 's' while 'p' borrows 's[*]'
int pair_view_dangles(std::string& s) {
  std::string_view sv = s;
  std::pair<std::string_view, int> p{sv, 1};
  s += std::string(100, 'x');
  return p.first.empty() ? 0 : p.first[0];
}

// En egen typ i paret: dess konstruktorer kan vara användarkod, så argumentet
// kan skrivas (och temporären `1` lånas). Meddelandet visar temporären.
// rules: STN-25, STN-62
// expect: not-stone: loans: 'p' borrows a temporary that is destroyed at the end of the full-expression: '1'
int pair_user_type(const std::string& s) {
  Plain pl{s};
  std::pair<Plain, int> p{pl, 1};
  return p.second;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"pair_view_literal", [] { return pair_view_literal("ab") == 3 ? 0 : 1; }},
    {"pair_view_parens", [] { return pair_view_parens("ab") == 1 ? 0 : 1; }},
    {"tuple_view", [] { return tuple_view("ab") == 1 ? 0 : 1; }},
    {"pair_iterator", [] { return pair_iterator({7}) == 7 ? 0 : 1; }},
    {"pair_same_view", [] { return pair_same_view("ab") == 4 ? 0 : 1; }},
    {"pair_view_dangles", [] { std::string s(40, 'a'); return pair_view_dangles(s) * 0; }},
    {"pair_user_type", [] { return pair_user_type("ab") == 1 ? 0 : 1; }})
#endif
