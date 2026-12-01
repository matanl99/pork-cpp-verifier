// Iteratorpar i std-konstruktorer (STN-135): (first, last) ska peka in i
// samma objekt, som för fria std-funktioner (STN-77). Tidigare godtogs
// subrange{v.begin(), w.end()}, och size() räknade mellan två vektorer.
// pork-args: --no-warnings
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// --- godtas -------------------------------------------------------------------

// Icke-const v inuti ett uttryck: konstruktorn läser bara.
// rules: STN-135
// expect: stone: assuming
int subrange_size(std::vector<int>& v) { return static_cast<int>(std::ranges::subrange{v.begin(), v.end()}.size()); }

// rules: STN-135
// expect: stone: assuming
int span_pair(const std::vector<int>& v) {
  std::span<const int> s(v.begin(), v.end());
  return static_cast<int>(s.size());
}

// rules: STN-135
// expect: stone: assuming
int copy_range(const std::vector<int>& v) {
  std::vector<int> x(v.begin(), v.end());
  return static_cast<int>(x.size());
}

// --- avvisas ------------------------------------------------------------------

// rules: STN-135
// expect: not-stone: loans: the range (first, last) of 'std::ranges::subrange
int subrange_mixed(const std::vector<int>& v, const std::vector<int>& w) {
  auto b = v.begin();
  auto e = w.end();
  auto r = std::ranges::subrange{b, e};
  return static_cast<int>(r.size());
}

// rules: STN-135
// expect: not-stone: loans: the range (first, last) of 'std::span<const int>::span'
int span_mixed(const std::vector<int>& v, const std::vector<int>& w) {
  std::span<const int> s(v.begin(), w.end());
  return static_cast<int>(s.size());
}

// rules: STN-135
// expect: not-stone: loans: the range (first, last) of 'std::vector<int>::vector'
int vector_mixed(const std::vector<int>& v, const std::vector<int>& w) {
  std::vector<int> x(v.begin(), w.end());
  return static_cast<int>(x.size());
}

// rules: STN-135
// expect: not-stone: loans: the range (first, last) of 'std::basic_string_view<char>::basic_string_view'
int view_mixed(const std::string& a, const std::string& b) {
  std::string_view s(a.begin(), b.end());
  return static_cast<int>(s.size());
}

// Lånet följs som för begin().
// rules: STN-135, STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int subrange_dangle(std::vector<int>& v) {
  auto r = std::ranges::subrange{v.begin(), v.end()};
  v.push_back(1);
  return static_cast<int>(r.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"subrange_size", [] { std::vector<int> v{1, 2}; return subrange_size(v) == 2 ? 0 : 1; }},
    {"span_pair", [] { const std::vector<int> v{1, 2}; return span_pair(v) == 2 ? 0 : 1; }},
    {"copy_range", [] { const std::vector<int> v{1, 2}; return copy_range(v) == 2 ? 0 : 1; }},
    {"subrange_mixed", [] { const std::vector<int> v{1, 2}; const std::vector<int> w{3}; return subrange_mixed(v, w) * 0; }},
    {"span_mixed", [] { const std::vector<int> v{1, 2}; const std::vector<int> w{3}; return span_mixed(v, w) * 0; }},
    {"vector_mixed", [] { const std::vector<int> v{1, 2}; const std::vector<int> w{3}; return vector_mixed(v, w) * 0; }},
    {"view_mixed", [] { const std::string a("ab"); const std::string b("c"); return view_mixed(a, b) * 0; }},
    {"subrange_dangle", [] { std::vector<int> v{1}; return subrange_dangle(v) * 0; }})
#endif
