// STN-142: iteratorpar i std-medlemsfunktioner som STN-137 inte täckte.
// s.replace(i1, i2, j1, j2) ([string.replace]: = replace(i1, i2,
// basic_string(j1, j2))): (i1, i2) är ett intervall i s, (j1, j2) ett
// intervall var som helst. forward_list::before_begin och insert_after(p, i, j)
// som insert. *bi = x genom en insert-iterator.
// pork-args: --no-warnings
#include <forward_list>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-142
// expect: stone: assuming
unsigned replace_from_other(const std::string& a) {
  std::string s = "abcdef";
  s.replace(s.begin() + 1, s.begin() + 3, a.begin(), a.end());
  return static_cast<unsigned>(s.size());
}

// rules: STN-142
// expect: stone: assuming
unsigned insert_after_range(const std::vector<int>& v) {
  std::forward_list<int> l;
  l.insert_after(l.before_begin(), v.begin(), v.end());
  return l.empty() ? 0u : static_cast<unsigned>(l.front());
}

// rules: STN-142, STN-134
// expect: stone: assuming
unsigned through_inserter(std::vector<int>& v) {
  auto bi = std::back_inserter(v);
  *bi = 1;
  *bi = 2;
  return static_cast<unsigned>(v.size());
}

// --- avvisas -------------------------------------------------------------------

// (i1, i2) ska vara ett intervall i s.
// rules: STN-142, STN-74
// expect: not-stone: loans: the iterator argument of 'std::basic_string<char>::replace' must point into 's'
unsigned replace_outside(const std::string& a, const std::string& b) {
  std::string s = "abcdef";
  s.replace(s.begin(), a.begin(), b.begin(), b.end());
  return static_cast<unsigned>(s.size());
}

// (j1, j2) ska peka in i samma objekt.
// rules: STN-142, STN-137
// expect: not-stone: loans: the range (first, last) of 'std::basic_string<char>::replace' is 'a[*]' to 'b[*]', which are not known to be the same object
unsigned replace_mixed(const std::string& a, const std::string& b) {
  std::string s = "abcdef";
  s.replace(s.begin(), s.end(), a.begin(), b.end());
  return static_cast<unsigned>(s.size());
}

// rules: STN-142, STN-137
// expect: not-stone: loans: the range (first, last) of 'std::forward_list<int>::insert_after' is 'v[*]' to 'w[*]', which are not known to be the same object
unsigned insert_after_mixed(const std::vector<int>& v, const std::vector<int>& w) {
  std::forward_list<int> l;
  l.insert_after(l.before_begin(), v.begin(), w.end());
  return l.empty() ? 0u : 1u;
}

// Insert-iteratorn håller v: en referens in i v dinglar efter *bi = x.
// rules: STN-142, STN-134
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
unsigned inserter_invalidates(std::vector<int>& v) {
  if (v.empty()) return 0;
  const int& r = v[0];
  auto bi = std::back_inserter(v);
  *bi = 1;
  return static_cast<unsigned>(r);
}

// Vyn som sätts in lånar tmp: out håller lånet efter *bi = x.
// rules: STN-142
// expect: not-stone: loans: stores a loan of 'tmp[*]', which does not outlive the function
unsigned inserted_view_dangles() {
  std::vector<std::string_view> out;
  auto bi = std::back_inserter(out);
  {
    std::string tmp = "abc";
    *bi = std::string_view(tmp);
  }
  return static_cast<unsigned>(out[0].size());
}

// Vyn lånar en sträng som lever längre: godtas.
// rules: STN-142
// expect: stone: assuming
unsigned inserted_view_ok(const std::string& a) {
  std::vector<std::string_view> out;
  auto bi = std::back_inserter(out);
  *bi = std::string_view(a);
  return static_cast<unsigned>(out[0].size());
}

// (j1, j2) i strängen själv: replace kopierar först ([string.replace]).
// rules: STN-142
// expect: stone: assuming
unsigned replace_from_self() {
  std::string s = "abcdef";
  s.replace(s.cbegin(), s.cbegin() + 2, s.cbegin() + 3, s.cend());
  return static_cast<unsigned>(s.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"replace_from_other", [] { return replace_from_other("XYZW") == 8u ? 0 : 1; }},
    {"insert_after_range", [] { return insert_after_range({1, 2, 3}) == 1u ? 0 : 1; }},
    {"through_inserter", [] { std::vector<int> v; return through_inserter(v) == 2u ? 0 : 1; }},
    {"replace_outside", [] { return replace_outside("xy", "z") == 6u ? 0 : 1; }},
    {"replace_mixed", [] { return replace_mixed("xy", "z") == 2u ? 0 : 1; }},
    {"insert_after_mixed", [] { return insert_after_mixed({1}, {2}) == 1u ? 0 : 1; }},
    {"inserter_invalidates", [] { std::vector<int> v{1}; v.shrink_to_fit(); return inserter_invalidates(v) == 1u ? 0 : 1; }},
    {"inserted_view_dangles", [] { return inserted_view_dangles() == 3u ? 0 : 1; }},
    {"inserted_view_ok", [] { return inserted_view_ok("xy") == 2u ? 0 : 1; }},
    {"replace_from_self", [] { return replace_from_self() == 7u ? 0 : 1; }})
#endif
