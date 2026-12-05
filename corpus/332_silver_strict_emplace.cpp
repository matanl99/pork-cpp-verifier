// SLV-71 med --silver-strict: emplace_back konverterar argumentet till
// elementtypen inne i std. Ett heltal som inte ryms i elementet tappar värdet
// (definierat sedan C++20) och är ett fynd bara med --silver-strict.
// pork-args: --silver --silver-strict
#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-53, SLV-71
// expect: stone: not silver: integer conversion out of range
int emplace_losing(int a) {
  std::vector<short> v;
  v.emplace_back(a);
  return v[0];
}

// rules: SLV-53, SLV-71
// expect: silver: assuming
int emplace_fitting(int a) {
  PORK_PRE(a > -100 && a < 100);
  std::vector<short> v;
  v.emplace_back(a);
  return v[0];
}

// En konstant som ryms kontrolleras inte.
// rules: SLV-53, SLV-71
// expect: silver: assuming
int emplace_constant() {
  std::vector<short> v;
  v.emplace_back(7);
  return v[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"emplace_fitting", [] { return emplace_fitting(-42) == -42 ? 0 : 1; }},
    {"emplace_constant", [] { return emplace_constant() == 7 ? 0 : 1; }})
#endif
