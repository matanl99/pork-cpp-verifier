// STN-154: en lambda till en std-funktion får skriva det den fångar med
// referens när det är en egen lokal eller värdeparameter som inget annat
// argument nämner. Fångsten räknas som ett T&-argument till anropet, så
// aliasreglerna och lånemodellen ser skrivningen.
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-154
// expect: stone: assuming
int sum(const std::vector<int>& v) {
  int s = 0;
  std::for_each(v.begin(), v.end(), [&s](const int x) { s += x; });
  return s;
}

// En värdeparameter är en egen lokal.
// rules: STN-154
// expect: stone: assuming
int add_all(const std::vector<int>& v, int base) {
  std::for_each(v.begin(), v.end(), [&base](int x) { base += x; });
  return base;
}

// rules: STN-154
// expect: stone: assuming
int two(const std::vector<int>& v) {
  int a = 0, b = 0;
  std::for_each(v.begin(), v.end(), [&](int x) {
    a += x;
    b -= x;
  });
  return a + b;
}

// En jämförare som räknar sina anrop.
// rules: STN-154
// expect: stone: assuming
int sort_count(std::vector<int> v) {
  int n = 0;
  std::sort(v.begin(), v.end(), [&n](int a, int b) {
    ++n;
    return a < b;
  });
  return n;
}

// --- avvisas ------------------------------------------------------------------

// Den skrivna fångsten nämns i ett annat argument (intervallet).
// rules: STN-154
// expect: not-stone: lambda argument writes 'v', captured by reference
void self(std::vector<int> v) {
  std::for_each(v.begin(), v.end(), [&v](int x) { v.push_back(x); });
}

// Intervallet via en referens till v: lånemodellen ser T&-argumentet.
// rules: STN-154, STN-62
// expect: not-stone: loans: operands 'v[*]' and 'v' of the call to 'std::for_each' may be the same object
void via_ref(std::vector<int> v) {
  std::vector<int>& r = v;
  std::for_each(r.begin(), r.end(), [&v](int x) { v.push_back(x); });
}

// Iteratorer tagna före anropet.
// rules: STN-154, STN-62
// expect: not-stone: loans: operands 'v[*]' and 'v' of the call to 'std::for_each' may be the same object
void iterators(std::vector<int> v) {
  auto b = v.begin();
  auto e = v.end();
  std::for_each(b, e, [&v](int x) { v.push_back(x); });
}

// En vy in i den skrivna strängen.
// rules: STN-154, STN-62
// expect: not-stone: loans: operands 's[*]' and 's' of the call to 'std::for_each' may be the same object
void view(std::string s) {
  std::string_view sv = s;
  std::for_each(sv.begin(), sv.end(), [&s](char c) { s += c; });
}

// find_if bara läser intervallet, men kör lambdan, som skriver v genom sitt
// lån: iteratorerna b och e pekar in i v.
// rules: STN-154, STN-62
// expect: not-stone: loans: operands 'v[*]' and 'v' of the call to 'std::find_if' may be the same object
int find_grow(std::vector<int> v) {
  auto b = v.begin();
  auto e = v.end();
  auto it = std::find_if(b, e, [&v](int x) {
    v.push_back(x);
    return x == 0;
  });
  return it == e ? 0 : 1;
}

// En räknare i ett predikat till find_if.
// rules: STN-154
// expect: stone: assuming
int find_count(const std::vector<int>& v) {
  int n = 0;
  auto it = std::find_if(v.begin(), v.end(), [&n](int x) {
    ++n;
    return x == 0;
  });
  return it == v.end() ? n : 0;
}

// En referensparameter är inte en egen lokal.
// rules: STN-154
// expect: not-stone: lambda argument writes 'out', captured by reference
void out_param(const std::vector<int>& v, int& out) {
  std::for_each(v.begin(), v.end(), [&out](int x) { out += x; });
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"sum", [] { return sum({1, 2, 3}) == 6 ? 0 : 1; }},
               {"add_all", [] { return add_all({1, 2}, 3) == 6 ? 0 : 1; }},
               {"two", [] { return two({1, 2}) == 0 ? 0 : 1; }},
               {"sort_count", [] { return sort_count({3, 1, 2}) > 0 ? 0 : 1; }},
               {"self", [] { self({}); return 0; }},
               {"via_ref", [] { via_ref({}); return 0; }},
               {"iterators", [] { iterators({}); return 0; }},
               {"view", [] { view(""); return 0; }},
               {"find_grow", [] { return find_grow({1}) == 0 ? 0 : 1; }},
               {"find_count", [] { return find_count({1, 0}) == 0 ? 0 : 1; }},
               {"out_param", [] { int o = 0; out_param({1}, o); return o == 1 ? 0 : 1; }})
#endif
