// m[k] som skrivmål (STN-133): insättningen och skrivningen ändrar båda m.
// pork-args: --no-warnings
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

struct Pair { int a; int b; };

// --- godtas -------------------------------------------------------------------

// rules: STN-133
// expect: stone: assuming
int word_count(const std::vector<std::string>& words) {
  std::map<std::string, int> m;
  for (const std::string& w : words) ++m[w];
  return m["a"];
}

// rules: STN-133
// expect: stone: assuming
void assign(std::map<int, int>& m) {
  m[1] = 2;
  m[2] += 3;
  m[3]++;
  m[1] += m[2];
}

// rules: STN-133
// expect: stone: assuming
void field(std::map<int, Pair>& m) { m[1].a = 2; }

// rules: STN-133
// expect: stone: assuming
void unordered(std::unordered_map<int, int>& m) { m[1] = static_cast<int>(m.size()); }

// rules: STN-133
// expect: stone: assuming
void append(std::map<int, std::vector<int>>& m, const std::vector<int>& v) {
  m[1].push_back(v[0]);
  m[2][0] = 3;
}

// Att skriva ett annat element medan ett lån lever är säkert.
// rules: STN-133
// expect: stone: assuming
int write_beside_loan(std::map<int, std::vector<int>>& m, int a, int b) {
  const int& r = m[a][0];
  m[b][0] = 1;
  return r;
}

// --- avvisas ------------------------------------------------------------------

// Insättning i nyckeln.
// rules: STN-133
// expect: not-stone: side effect inside expression: call to 'std::map<int, int>::operator[]'
void self_key(std::map<int, int>& m) { m[m[1]] = 2; }

// rules: STN-133
// expect: not-stone: side effect inside expression: call to 'std::map<int, int>::operator[]'
int in_expression(std::map<int, int>& m) { return m[1] + m[2]; }

// rules: STN-133, STN-62
// expect: not-stone: loans: changes 'm[*]' while 'r' borrows 'm[*][*]'
int clear_beside_loan(std::map<int, std::vector<int>>& m, int a, int b) {
  const int& r = m[a][0];
  m[b].clear();
  return r;
}

// rules: STN-133, STN-62
// expect: not-stone: loans: changes 'm' while 'r' borrows 'm[*]'
int dangle(std::map<int, int>& m) {
  int& r = m[1];
  m.clear();
  m[2] = r;
  return m[2];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"word_count", [] { return word_count({"a", "b", "a"}) == 2 ? 0 : 1; }},
    {"assign", [] { std::map<int, int> m; assign(m); return m[1] == 5 && m[3] == 1 ? 0 : 1; }},
    {"field", [] { std::map<int, Pair> m; field(m); return m[1].a == 2 ? 0 : 1; }},
    // Högerledet före vänsterledet (C++17): size() är 0 innan m[1] sätts in.
    {"unordered", [] { std::unordered_map<int, int> m; unordered(m); return m[1] == 0 ? 0 : 1; }},
    {"append", [] { std::map<int, std::vector<int>> m{{2, {0}}}; append(m, {7}); return m[1][0] == 7 && m[2][0] == 3 ? 0 : 1; }},
    {"write_beside_loan", [] { std::map<int, std::vector<int>> m{{1, {5}}}; return write_beside_loan(m, 1, 1) == 1 ? 0 : 1; }})
#endif
