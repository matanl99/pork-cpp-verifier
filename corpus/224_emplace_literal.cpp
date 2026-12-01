// En strängliteral till emplace_back i en behållare av std::string (STN-29):
// elementet blir en egen kopia av texten, som med push_back("abc").
// pork-args: --no-warnings
#include <deque>
#include <string>
#include <vector>

// rules: STN-29
// expect: stone: assuming
int vector_emplace() {
  std::vector<std::string> d;
  d.reserve(3);
  d.emplace_back("hello world string");
  d.emplace_back("abc", 2);
  return static_cast<int>(d.size() + d[1].size());
}

// rules: STN-29
// expect: stone: assuming
int deque_emplace() {
  std::deque<std::string> d;
  d.emplace_front("abc");
  d.emplace(d.begin(), "x");
  return static_cast<int>(d.size());
}

// Bara vanlig char: en bred literal är fortfarande en pekare.
// rules: STN-29
// expect: not-stone: expression of type const wchar_t[2] (StringLiteral)
int wide_emplace() {
  std::vector<std::wstring> d;
  d.emplace_back(L"x");
  return static_cast<int>(d.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"vector_emplace", [] { return vector_emplace() == 4 ? 0 : 1; }},
    {"deque_emplace", [] { return deque_emplace() == 2 ? 0 : 1; }})
#endif
