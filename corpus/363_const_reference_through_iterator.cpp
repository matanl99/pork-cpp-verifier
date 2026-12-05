// P-7 (STN-37): en const-referens bunden till ett avrefererat iteratoranrop
// (`*c.begin()`, `c.find(k)->second`) läser bara, som `int e = *c.begin();`.
// begin och find har access i summaries/std.txt: de ändrar inte c. Att
// referensen förblir giltig avgör lånemodellen.

#include <map>
#include <string>
#include <vector>

// rules: STN-37
// expect: stone: assuming
int first(std::vector<int>& c) {
  const auto& e = *c.begin();
  return e;
}

// rules: STN-37
// expect: stone: assuming
int found(std::map<int, int>& c) {
  const auto& e = c.find(1)->second;
  return e;
}

// rules: STN-37
// expect: stone: assuming
std::size_t name_size(std::map<int, std::string>& c) {
  const std::string& name = c.find(1)->second;
  return name.size();
}

// Referensen lever när c ändras.
// rules: STN-37
// expect: not-stone: loans: changes 'c' while 'e' borrows 'c[*]' and is used later
int dangling(std::vector<int>& c) {
  const auto& e = *c.begin();
  c.push_back(1);
  return e;
}

// rules: STN-37
// expect: not-stone: loans: changes 'c' while 'e' borrows 'c[*].second' and is used later
int erased(std::map<int, int>& c) {
  const auto& e = c.find(1)->second;
  c.erase(1);
  return e;
}

// Värdet är läst innan c ändras.
// rules: STN-37
// expect: stone: assuming
int read_before(std::vector<int>& c) {
  const auto& e = *c.begin();
  int x = e;
  c.push_back(1);
  return x;
}

// P-7 punkt 1: en icke-const referens och en tilldelning är en skrivning till
// c genom en öppen väg, som c.front() (STN-37).
// rules: STN-37
// expect: stone: assuming
int written(std::vector<int>& c) {
  if (c.empty()) return 0;
  auto& e = *c.begin();
  e = 2;
  return e;
}

// rules: STN-37
// expect: stone: assuming
void ref_find(std::map<int, int>& m) {
  auto it0 = m.find(1);
  if (it0 == m.end()) return;
  auto& e = m.find(1)->second;
  e = 5;
}

// rules: STN-37
// expect: stone: assuming
void direct_begin(std::vector<int>& c) {
  if (c.empty()) return;
  *c.begin() = 5;
}

// rules: STN-37
// expect: stone: assuming
void direct_find(std::map<int, int>& m) {
  if (m.find(1) == m.end()) return;
  m.find(1)->second = 5;
}

// e dinglar om c omallokerar: lånemodellen underkänner.
// rules: STN-37, STN-62
// expect: not-stone: loans: changes 'c' while 'e' borrows 'c[*]' and is used later
// loans: rejected: changes 'c' while 'e' borrows 'c[*]' and is used later
int write_then_grow(std::vector<int>& c) {
  if (c.empty()) return 0;
  auto& e = *c.begin();
  c.push_back(1);
  e = 5;
  return 0;
}

// rules: STN-37, STN-62
// expect: not-stone: loans: changes 'm' while 'e' borrows 'm[*].second' and is used later
// loans: rejected: changes 'm' while 'e' borrows 'm[*].second' and is used later
int find_then_erase(std::map<int, int>& m) {
  auto& e = m.find(1)->second;
  m.erase(1);
  e = 5;
  return 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"written", [] { std::vector<int> c{1, 2}; return written(c) == 2 && c[0] == 2 ? 0 : 1; }},
    {"ref_find", [] { std::map<int, int> m{{1, 1}}; ref_find(m); return m[1] == 5 ? 0 : 1; }},
    {"direct_begin", [] { std::vector<int> c{1}; direct_begin(c); return c[0] == 5 ? 0 : 1; }},
    {"direct_find", [] { std::map<int, int> m{{1, 1}}; direct_find(m); return m[1] == 5 ? 0 : 1; }})
#endif
