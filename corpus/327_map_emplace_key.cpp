// STN-168: emplace(k, v) i en map med två argument konstruerar elementet som
// pair(k, v) ([pairs.pair]): k initierar nyckeln, v värdet. En del av en typ som
// inte bär lån (std::string) kan inte referera till något, så ett argument som
// initierar den lagrar inget lån, också när elementets andra del bär lån.
// Andra former (ett argument, piecewise_construct) är försiktiga som förut.
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>

#define GROW(s) for (int i = 0; i < n; ++i) s += "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"

struct Holder {
  std::span<const char> text;
};

// --- godtas -------------------------------------------------------------------

// Nyckeln är en kopia av vyn: m lånar inte s.
// rules: STN-168
// expect: stone: assuming
std::size_t view_key(int n) {
  std::string s = "abc";
  std::map<std::string, Holder> m;
  m.emplace(std::string_view(s), Holder{});
  GROW(s);
  return m.size();
}

// En temporär vy som nyckel (som i nlohmann::json:s operator[]).
// rules: STN-168
// expect: stone: assuming
std::size_t temporary_view_key() {
  std::map<std::string, Holder> m;
  m.emplace(std::string_view("k"), Holder{});
  m.emplace(std::string_view("l"), Holder{});
  return m.size();
}

// rules: STN-168
// expect: stone: assuming
std::size_t pointer_key(int n) {
  std::string s = "abc";
  std::unordered_map<std::string, Holder> m;
  m.emplace(s.c_str(), Holder{});
  GROW(s);
  return m.size();
}

// --- avvisas ------------------------------------------------------------------

// Nyckeltypen bär lån.
// rules: STN-168
// expect: not-stone: loans: changes 's' while 'm' borrows 's[*]'
std::size_t view_in_key_type(int n) {
  std::string s = "abc";
  std::string_view v = s;
  std::map<std::string_view, int> m;
  m.emplace(v, 1);
  GROW(s);
  return m.begin()->first.size();
}

// Värdet bär lån: nyckeln är en kopia, värdet inte.
// rules: STN-168
// expect: not-stone: loans: changes 's' while 'm' borrows 's[*]'
char view_in_value(int n) {
  std::string s = "abc";
  std::string_view v = s;
  std::map<std::string, std::string_view> m;
  std::string k = "k";
  m.emplace(k, v);
  GROW(s);
  return m.begin()->second[0];
}

// Ett argument (ett par): försiktigt som förut, kartan lånar paret.
// rules: STN-168
// expect: not-stone: loans: 'm' borrows a temporary that is destroyed at the end of the full-expression
char one_pair_argument(int n) {
  std::string s = "abc";
  std::string_view v = s;
  std::map<std::string, std::string_view> m;
  m.emplace(std::pair<std::string_view, std::string_view>(v, v));
  GROW(s);
  return m.begin()->second[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"view_key", [] { return view_key(5) == 1 ? 0 : 1; }},
    {"temporary_view_key", [] { return temporary_view_key() == 2 ? 0 : 1; }},
    {"pointer_key", [] { return pointer_key(5) == 1 ? 0 : 1; }},
    {"view_in_key_type", [] { return view_in_key_type(5) == 3 ? 0 : 1; }},
    {"view_in_value", [] { return view_in_value(5) == 'a' ? 0 : 1; }},
    {"one_pair_argument", [] { return one_pair_argument(5) == 'a' ? 0 : 1; }}
)
#endif
