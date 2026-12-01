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

// --- avvisas ------------------------------------------------------------------

// Skrivning genom iteratorn: inte en läsning.
// rules: STN-37
// expect: not-stone: assignment through an accessor needs a variable or field as object
int write_begin(std::vector<int>& c) {
  if (c.empty()) return 0;
  *c.begin() = 3;
  return c[0];
}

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
    {"find_second", [] { std::map<int, int> m{{1, 5}}; return find_second(m) == 5 ? 0 : 1; }})
#endif
