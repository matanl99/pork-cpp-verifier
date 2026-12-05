// Ett icke-const begin() eller find() inuti ett uttryck (STN-37): std.txt
// säger access, så anropet läser bara behållaren när iteratorn avrefereras
// och bara läses. Samma som `auto it = c.begin(); return *it;`.
// pork-args: --no-warnings
#include <map>
#include <vector>

// --- godtas -------------------------------------------------------------------

// rules: STN-37
// expect: stone: assuming
int deref_begin(std::vector<int>& c) { return c.empty() ? 0 : *c.begin(); }

// rules: STN-37
// expect: stone: assuming
int find_second(std::map<int, int>& m) { return m.contains(1) ? m.find(1)->second : 0; }

// Skrivning genom iteratorn: en skrivning till c genom en öppen väg, som
// c.front() = 3 (P-7).
// rules: STN-37
// expect: stone: assuming
int write_begin(std::vector<int>& c) {
  if (c.empty()) return 0;
  *c.begin() = 3;
  return c[0];
}

// --- avvisas ------------------------------------------------------------------

// rules: STN-37, STN-20
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::push_back'
int order(std::vector<int>& c) {
  if (c.empty()) return 0;
  return *c.begin() + (c.push_back(1), 0);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"deref_begin", [] { std::vector<int> c{4}; return deref_begin(c) == 4 ? 0 : 1; }},
    {"find_second", [] { std::map<int, int> m{{1, 5}}; return find_second(m) == 5 ? 0 : 1; }},
    {"write_begin", [] { std::vector<int> c{4}; return write_begin(c) == 3 ? 0 : 1; }})
#endif
