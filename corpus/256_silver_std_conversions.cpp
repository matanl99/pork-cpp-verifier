// SLV-71: ett argument som std-koden konverterar till elementtypen (pair-,
// tuple- och optional-konstruktorer, optional::operator=, value_or) har samma
// regler som en implicit konvertering hos anroparen: flyttal -> heltal utanför
// intervallet är odefinierat ([conv.fpint]), ett smalare flyttal som svämmar
// över likaså ([conv.double]). Översättningen gjorde förut en ren C-cast.
// pork-args: --silver
#include <optional>
#include <pork/annotations.hpp>
#include <tuple>
#include <utility>

// rules: SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
int pair_from_double(double d) {
  std::pair<int, int> p(d, 0);
  return p.first;
}

// rules: SLV-71
// expect: silver: assuming
int pair_from_double_ok(double d) {
  PORK_PRE(d > -1000.0 && d < 1000.0);
  std::pair<int, int> p(d, 0);
  return p.first;
}

// rules: SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
int tuple_from_double(double d) {
  std::tuple<int, int> t(d, 1);
  return std::get<0>(t);
}

// rules: SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
int optional_from_double(double d) {
  std::optional<int> o(d);
  return o.value_or(0);
}

// rules: SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
int optional_assign_double(double d) {
  std::optional<int> o;
  o = d;
  return o.value_or(0);
}

// rules: SLV-71
// expect: stone: not silver: float-to-integer conversion out of range
int value_or_double(const std::optional<int>& o, double d) { return o.value_or(d); }

// rules: SLV-71
// expect: stone: not silver: floating-point conversion overflow
float pair_narrow_float(double d) {
  std::pair<float, int> p(d, 0);
  return p.first;
}

// int -> long ryms alltid.
// rules: SLV-71
// expect: silver: assuming
long pair_widen(int a) {
  std::pair<long, long> p(a, a);
  return p.first + p.second;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"pair_from_double", [] { return pair_from_double(1e20) == 0 ? 0 : 1; }},
    {"pair_from_double_ok", [] { return pair_from_double_ok(12.5) == 12 ? 0 : 1; }},
    {"tuple_from_double", [] { return tuple_from_double(1e20) == 0 ? 0 : 1; }},
    {"optional_from_double", [] { return optional_from_double(1e20) == 0 ? 0 : 1; }},
    {"optional_assign_double", [] { return optional_assign_double(1e20) == 0 ? 0 : 1; }},
    {"value_or_double", [] { return value_or_double(std::nullopt, 1e20) == 0 ? 0 : 1; }},
    {"pair_narrow_float", [] { return pair_narrow_float(1e300) > 1e38f ? 0 : 1; }},
    {"pair_widen", [] { return pair_widen(2147483647) == 4294967294L ? 0 : 1; }})
#endif
