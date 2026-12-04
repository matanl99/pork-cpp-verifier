// pork-args: --silver
//
// Översättningsfel från granskningen 2026-12-04 (G5, G6, G7, G9, G10): C som
// inte typkontrollerade eller falska fynd. Inget av dem var osunt.
#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include <pork/annotations.hpp>

// --- G5: const std::string& i en lambda är en pekare (SLV-59) ----------------

// rules: SLV-59
// expect: silver: assuming
bool any_empty(const std::vector<std::string>& names) {
  return std::any_of(names.begin(), names.end(), [](const std::string& s) { return s.empty(); });
}

// rules: SLV-59
// expect: silver: assuming
std::size_t visit_string(const std::variant<std::string, int>& v) {
  return std::visit([](const auto& x) -> std::size_t {
    if constexpr (std::is_same_v<std::decay_t<decltype(x)>, std::string>)
      return x.size();
    else
      return 0;
  }, v);
}

// --- G6: .second efter at() är fältet (SLV-58) -------------------------------

// rules: SLV-58
// expect: silver: assuming
int at_second(const std::map<int, std::pair<int, int>>& m) {
  if (!m.contains(1)) return 0;
  return m.at(1).second;
}

// rules: SLV-58
// expect: silver: assuming
int at_first(const std::map<int, std::pair<int, int>>& m) {
  if (!m.contains(1)) return 0;
  return m.at(1).first;
}

// --- G7: optional = optional av annan typ (SLV-23) ----------------------------

// rules: SLV-23
// expect: stone: not silver: cannot translate to C: assignment from std::optional<int> to std::optional<long> (not translated yet)
long optional_other_type(std::optional<int> b) {
  std::optional<long> a;
  a = b;
  return a.value_or(0);
}

// rules: SLV-23
// expect: silver: assuming
long optional_same_type(std::optional<long> b) {
  // expect-warning: the initialisation of 'a' has no effect
  std::optional<long> a;
  a = b;
  return a.value_or(0);
}

// --- G9: en destruktor behöver inte återställa invarianten (SLV-93) -----------

struct Res {
  int n = 1;
  // rules: SLV-19, SLV-93
  // expect: silver
  PORK_INVARIANT(n > 0);
  // rules: SLV-93
  // expect: silver
  ~Res() { n = 0; }
};

// rules: SLV-93
// expect: silver
int with_destructor(int) {
  Res r;
  return r.n;
}

// --- G10: return i en lambda har lambdans returtyp (SLV-94) -------------------

// rules: SLV-94
// expect: silver
const int* lambda_in_pointer_function(const int& a, bool yes) {
  auto zero = [](int k) { return k - k; };
  if (zero(3) != 0 || !yes) return nullptr;
  return nullptr;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"any_empty", [] { return any_empty({"a", ""}) ? 0 : 1; }},
    {"visit_string", [] { return visit_string(std::string("abc")) == 3 ? 0 : 1; }},
    {"at_second", [] { std::map<int, std::pair<int, int>> m{{1, {2, 3}}}; return at_second(m) == 3 ? 0 : 1; }},
    {"at_first", [] { std::map<int, std::pair<int, int>> m{{1, {2, 3}}}; return at_first(m) == 2 ? 0 : 1; }},
    {"optional_same_type", [] { return optional_same_type(4L) == 4 ? 0 : 1; }},
    {"with_destructor", [] { return with_destructor(0) == 1 ? 0 : 1; }},
    {"lambda_in_pointer_function", [] { int a = 1; return lambda_in_pointer_function(a, true) == nullptr ? 0 : 1; }})
#endif
