// Lån som en lambda lagrar i det den fångar med referens (STN-116). Lånet
// syntes inte efter anropet; ASan: heap-use-after-free. Hittat i en
// granskning (stödmatrisen, false_stone_lambda_stored_loan).

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct View {
  std::span<const unsigned> s;
};
struct Name {
  std::string_view n;
};

// rules: STN-116
// expect: not-stone: loans: 'w' borrows 'v', which goes out of scope at line 25 while 'w' is used at line 26
unsigned out_of_scope() {
  View w{};
  {
    const std::vector<unsigned> v{1u};
    auto f = [&w, &v] { w.s = v; };
    f();
  }
  return w.s.empty() ? 0u : w.s[0];
}

// rules: STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned changed_while_borrowed(std::vector<unsigned>& v) {
  View w{};
  auto f = [&w, &v] { w.s = v; };
  f();
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// rules: STN-116
// expect: not-stone: loans: changes 'str' while 'n' borrows 'str[*]' and is used later
unsigned view_in_struct(std::string& str) {
  Name n{};
  auto f = [&n, &str] { n.n = str; };
  f();
  str += "a longer text that does not fit in the small buffer";
  return n.n.empty() ? 0u : static_cast<unsigned>(n.n[0]);
}

// rules: STN-116
// expect: not-stone: loans: changes 'v' while 's' borrows 'v[*]' and is used later
unsigned plain_span(std::vector<unsigned>& v) {
  std::span<const unsigned> s;
  auto f = [&s, &v] { s = v; };
  f();
  v.push_back(1u);
  return s.empty() ? 0u : s[0];
}

// rules: STN-116
// expect: not-stone: loans: changes 'v' while 's' borrows 'v[*]' and is used later
unsigned nested(std::vector<unsigned>& v) {
  std::span<const unsigned> s;
  auto outer = [&] {
    auto inner = [&] { s = v; };
    inner();
  };
  outer();
  v.push_back(1u);
  return s.empty() ? 0u : s[0];
}

// Lånet ur lambdans argument.
// rules: STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned from_argument(std::vector<unsigned>& v) {
  View w{};
  auto f = [&w](const std::vector<unsigned>& x) { w.s = x; };
  f(v);
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// Lånet in i lambdans T&-argument.
// rules: STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned into_argument(std::vector<unsigned>& v) {
  View w{};
  auto f = [&v](View& out) { out.s = v; };
  f(w);
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// Ingen ändring medan lånet lever.
// rules: STN-116
// expect: stone: assuming type std::span, type std::vector
unsigned unchanged(const std::vector<unsigned>& v) {
  View w{};
  auto f = [&w, &v] { w.s = v; };
  f();
  return w.s.empty() ? 0u : w.s[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"out_of_scope", [] { return static_cast<int>(out_of_scope() != 1u); }},
    {"changed_while_borrowed", [] { std::vector<unsigned> v{1u}; return static_cast<int>(changed_while_borrowed(v) != 1u); }},
    {"view_in_struct", [] { std::string s(40, 'x'); return static_cast<int>(view_in_struct(s) != 'x'); }},
    {"plain_span", [] { std::vector<unsigned> v{1u}; return static_cast<int>(plain_span(v) != 1u); }},
    {"nested", [] { std::vector<unsigned> v{1u}; return static_cast<int>(nested(v) != 1u); }},
    {"from_argument", [] { std::vector<unsigned> v{1u}; return static_cast<int>(from_argument(v) != 1u); }},
    {"into_argument", [] { std::vector<unsigned> v{1u}; return static_cast<int>(into_argument(v) != 1u); }},
    {"unchanged", [] { std::vector<unsigned> v{1u}; return static_cast<int>(unchanged(v) != 1u); }})
#endif
