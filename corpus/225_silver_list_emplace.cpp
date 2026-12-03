// SLV-53: klammerlista, emplace_back och reserve i Silver.
// pork-args: --silver --no-warnings --vector-growth=0
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
#include <pork/annotations.hpp>
#include <string>
#include <vector>

// rules: SLV-53
// expect: silver: assuming
int list_ok() { std::vector<int> v{1, 2, 3}; return v[2]; }

// rules: SLV-53
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int list_bad() { std::vector<int> v{1, 2, 3}; return v[3]; }

// rules: SLV-53
// expect: silver: assuming
int list_strings() { std::vector<std::string> v{"ab", "c"}; return static_cast<int>(v[0].size() + v[1].size()); }

// rules: SLV-53
// expect: silver: assuming
int string_list() { std::string s{'a', 'b'}; return s[1]; }

// rules: SLV-53
// expect: stone: not silver: std::vector may grow beyond 16 elements
int list_too_long() { std::vector<int> v{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17}; return v[0]; }

// rules: SLV-53
// expect: silver: assuming
int emplace_value() {
  std::vector<int> v;
  const int x = v.emplace_back(7);
  v.emplace_back();
  return x + v[0] + v[1];
}

// rules: SLV-53
// expect: silver: assuming
int emplace_strings() {
  std::vector<std::string> d;
  d.reserve(3);
  d.emplace_back("hello");
  d.emplace_back("world!");
  return static_cast<int>(d[0].size() + d[1].size());
}

// rules: SLV-53
// expect: stone: not silver: std::string may grow beyond 16 elements
int emplace_long_string() {
  std::vector<std::string> d;
  d.emplace_back("hello world string");
  return static_cast<int>(d.size());
}

// rules: SLV-53
// expect: stone: not silver: std::vector may grow beyond 16 elements
// expect[esbmc]: stone: not silver: dereference failure: array bounds violated
int emplace_over(int n) {
  PORK_PRE(n >= 0 && n <= 20);
  std::vector<int> v;
  for (int i = 0; i < n; ++i) v.emplace_back(i);
  return static_cast<int>(v.size());
}

// reserve ändrar inte storleken.
// rules: SLV-53
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int reserve_no_size() {
  std::vector<int> v;
  v.reserve(4);
  return v[0];
}

// rules: SLV-53
// expect: stone: not silver: cannot translate to C: std::vector::emplace_back with an argument of type int
int emplace_conversion() { std::vector<double> v; v.emplace_back(1); return static_cast<int>(v.size()); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"list_ok", [] { return list_ok() == 3 ? 0 : 1; }},
    {"list_strings", [] { return list_strings() == 3 ? 0 : 1; }},
    {"string_list", [] { return string_list() == 'b' ? 0 : 1; }},
    {"emplace_value", [] { return emplace_value() == 14 ? 0 : 1; }},
    {"emplace_strings", [] { return emplace_strings() == 11 ? 0 : 1; }})
#endif
