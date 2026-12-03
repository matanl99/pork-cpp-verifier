// SLV-67: std::span<const T, N> med fast storlek som parameter. Storleken är
// N ([span.overview]); testramen ger exakt N element. N större än
// --vector-bound översätts inte (loopar över spans begränsas till gränsen).
// pork-args: --silver
#include <cstddef>
#include <span>

// rules: SLV-67
// expect: silver: assuming
int first(std::span<const int, 4> s) { return s[0]; }

// rules: SLV-67
// expect: silver: assuming
int last(std::span<const int, 4> s) { return s[3]; }

// Index N är utanför.
// rules: SLV-67
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int past_end(std::span<const int, 4> s) { return s[4]; }

// size() är N.
// rules: SLV-67
// expect: silver: assuming
int by_size(std::span<const int, 4> s) {
  int table[4] = {};
  return table[s.size() - 1];
}

// Summan över alla N element: varje varv prövas.
// rules: SLV-67
// expect: stone: not silver: arithmetic overflow
int sum(std::span<const int, 4> s) {
  int t = 0;
  for (int x : s) t += x;
  return t;
}

// rules: SLV-67
// expect: silver: assuming
long long sum_wide(std::span<const int, 4> s) {
  long long t = 0;
  for (int x : s) t += x;
  return t;
}

// Större än gränsen: översätts inte.
// rules: SLV-67
// expect: stone: not silver: cannot translate to C: std::span<const int, 40> with extent 40 above --vector-bound
int big(std::span<const int, 40> s) { return s[39]; }

// En dynamisk span redovisas som span, inte vektor.
// rules: SLV-67
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int dynamic(std::span<const int> s) { return s[0]; }

#ifdef PORK_RUN
#include <array>
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"first", [] { std::array<int, 4> a{1, 2, 3, 4}; return first(a) == 1 ? 0 : 1; }},
    {"last", [] { std::array<int, 4> a{1, 2, 3, 4}; return last(a) == 4 ? 0 : 1; }},
    {"past_end", [] { std::array<int, 4> a{1, 2, 3, 4}; return past_end(a) == 0 ? 0 : 1; }},
    {"by_size", [] { std::array<int, 4> a{}; return by_size(a) == 0 ? 0 : 1; }},
    {"sum", [] { std::array<int, 4> a{2147483647, 1, 0, 0}; return sum(a) == 0 ? 0 : 1; }},
    {"sum_wide", [] { std::array<int, 4> a{1, 2, 3, 4}; return sum_wide(a) == 10 ? 0 : 1; }},
    {"big", [] { std::array<int, 40> a{}; return big(a) == 0 ? 0 : 1; }},
    {"dynamic", [] { std::array<int, 0> a{}; return dynamic(a) == 0 ? 0 : 1; }})
#endif
