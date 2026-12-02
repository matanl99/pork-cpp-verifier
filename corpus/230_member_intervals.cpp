// Iteratorpar i std-medlemsfunktioner (STN-137): (first, last) ska peka in i
// samma objekt, som för konstruktorerna (STN-135). Hittat i en elak runda
// 2026-12-02: x.assign(v.begin(), w.end()), x.insert(x.end(), v.begin(),
// w.end()), s.append(a.begin(), b.end()), s.assign(...) och
// set.insert(v.begin(), w.end()) var Stone och larmade under ASan eller
// _GLIBCXX_DEBUG.
// pork-args: --no-warnings
#include <deque>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-137
// expect: stone: assuming
int assign_ok(const std::vector<int>& v) {
  std::vector<int> x;
  x.assign(v.begin(), v.end());
  return static_cast<int>(x.size());
}

// rules: STN-137
// expect: stone: assuming
int insert_ok(const std::vector<int>& v) {
  std::vector<int> x{1};
  x.insert(x.end(), v.begin(), v.end());
  return static_cast<int>(x.size());
}

// rules: STN-137
// expect: stone: assuming
int append_ok(const std::string& a) {
  std::string s("x");
  s.append(a.begin(), a.end());
  return static_cast<int>(s.size());
}

// rules: STN-137
// expect: stone: assuming
int set_insert_ok(const std::vector<int>& v) {
  std::set<int> s;
  s.insert(v.begin(), v.end());
  return static_cast<int>(s.size());
}

// rules: STN-137
// expect: stone: assuming
int list_insert_ok(const std::vector<int>& v) {
  std::list<int> l;
  l.insert(l.end(), v.begin(), v.end());
  return static_cast<int>(l.size());
}

// --- avvisas ------------------------------------------------------------------

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::vector<int>::assign' is 'v[*]' to 'w[*]', which are not known to be the same object
int assign_mixed(const std::vector<int>& v, const std::vector<int>& w) {
  std::vector<int> x;
  x.assign(v.begin(), w.end());
  return static_cast<int>(x.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::vector<int>::insert' is 'v[*]' to 'w[*]', which are not known to be the same object
int insert_mixed(const std::vector<int>& v, const std::vector<int>& w) {
  std::vector<int> x;
  x.insert(x.end(), v.begin(), w.end());
  return static_cast<int>(x.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::basic_string<char>::append' is 'a[*]' to 'b[*]', which are not known to be the same object
int append_mixed(const std::string& a, const std::string& b) {
  std::string s;
  s.append(a.begin(), b.end());
  return static_cast<int>(s.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::basic_string<char>::assign' is 'a[*]' to 'b[*]', which are not known to be the same object
int string_assign(const std::string& a, const std::string& b) {
  std::string s;
  s.assign(a.begin(), b.end());
  return static_cast<int>(s.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::set<int>::insert' is 'v[*]' to 'w[*]', which are not known to be the same object
int set_insert(const std::vector<int>& v, const std::vector<int>& w) {
  std::set<int> s;
  s.insert(v.begin(), w.end());
  return static_cast<int>(s.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::map<int, int>::insert' is 'v[*]' to 'w[*]', which are not known to be the same object
int map_insert(const std::vector<std::pair<const int, int>>& v, const std::vector<std::pair<const int, int>>& w) {
  std::map<int, int> m;
  m.insert(v.begin(), w.end());
  return static_cast<int>(m.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::unordered_set<int>::insert' is 'v[*]' to 'w[*]', which are not known to be the same object
int uset_insert(const std::vector<int>& v, const std::vector<int>& w) {
  std::unordered_set<int> s;
  s.insert(v.begin(), w.end());
  return static_cast<int>(s.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::list<int>::insert' is 'v[*]' to 'w[*]', which are not known to be the same object
int list_insert(const std::vector<int>& v, const std::vector<int>& w) {
  std::list<int> l;
  l.insert(l.end(), v.begin(), w.end());
  return static_cast<int>(l.size());
}

// rules: STN-137
// expect: not-stone: loans: the range (first, last) of 'std::deque<int>::assign' is 'v[*]' to 'w[*]', which are not known to be the same object
int deque_assign(const std::vector<int>& v, const std::vector<int>& w) {
  std::deque<int> d;
  d.assign(v.begin(), w.end());
  return static_cast<int>(d.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
#define TWO const std::vector<int> v{1, 2}; const std::vector<int> w{3};
PORK_RUN_CASES(
    {"assign_ok", [] { TWO return assign_ok(v) == 2 ? 0 : 1; }},
    {"insert_ok", [] { TWO return insert_ok(v) == 3 ? 0 : 1; }},
    {"append_ok", [] { return append_ok("ab") == 3 ? 0 : 1; }},
    {"set_insert_ok", [] { TWO return set_insert_ok(v) == 2 ? 0 : 1; }},
    {"list_insert_ok", [] { TWO return list_insert_ok(v) == 2 ? 0 : 1; }},
    {"assign_mixed", [] { TWO return assign_mixed(v, w) * 0; }},
    {"insert_mixed", [] { TWO return insert_mixed(v, w) * 0; }},
    {"append_mixed", [] { return append_mixed("ab", "c") * 0; }},
    {"string_assign", [] { return string_assign("ab", "c") * 0; }},
    {"set_insert", [] { TWO return set_insert(v, w) * 0; }},
    {"map_insert", [] { const std::vector<std::pair<const int, int>> v{{1, 1}}; const std::vector<std::pair<const int, int>> w{{2, 2}}; return map_insert(v, w) * 0; }},
    {"uset_insert", [] { TWO return uset_insert(v, w) * 0; }},
    {"list_insert", [] { TWO return list_insert(v, w) * 0; }},
    {"deque_assign", [] { TWO return deque_assign(v, w) * 0; }})
#endif
