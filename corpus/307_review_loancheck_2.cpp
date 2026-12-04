// Falskt stone i lånemodellen, del två (granskning av LoanCheck 2026-12-04,
// LC7, LC10–LC13).
#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// LC7: ett lån lagrat genom initierarlistan lever efter konstruktorn.
struct H {
  std::string_view v;
  // rules: STN-62
  // expect: not-stone: loans: changes 's' while '*this.v' holds a loan of 's[*]', which outlives the function
  explicit H(std::string& s) : v(s) { s.append(100, 'x'); }
};
struct HOk {
  std::string_view v;
  // rules: STN-62
  // expect: stone: assuming
  explicit HOk(const std::string& s) : v(s) {}
};
struct N {
  std::string name;
  std::string_view view;
  // rules: STN-62
  // expect: not-stone: initializer of 'view' uses *this
  // loans: rejected: stores a loan of '*this.name[*]' in '*this.view', which may be the same object
  explicit N(std::string n) : name(std::move(n)), view(name) {}
};

// LC10: ett annat fält i samma objekt pekar in i det döda fältet.
struct V {
  std::string_view sv;
  std::span<const std::string_view> sp;
};
// rules: STN-62
// expect: not-stone: loans: changes 'src' while 's' borrows 'src[*]' and is used later
char self_span(std::string& src) {
  V s{src, {}};
  s.sp = std::span<const std::string_view>(&s.sv, 1);
  src.append(100, 'x');
  return s.sp[0][0];
}

// LC11: två vyer som värdeargument till en egen funktion kan vara alias.
// rules: STN-62
// expect: stone: assuming
int two_spans(std::span<std::vector<int>> a, std::span<const std::vector<int>> b) {
  const int& r = b[0][0];
  a[0].push_back(1);
  return r;
}
// rules: STN-62
// expect: not-stone: loans: operands 'm[*]' and 'm[*]' of the call to 'two_spans' may be the same object
int call_spans(std::vector<std::vector<int>>& m) { return two_spans(m, m); }
// rules: STN-62
// expect: stone: assuming
int call_spans_distinct(std::vector<std::vector<int>>& m, std::vector<std::vector<int>>& n) {
  return two_spans(m, n);
}

// LC12: två anrop genom den anropades lokala referens är inte samma bindning.
struct Game {
  std::vector<std::vector<int>> rows;
};
struct View {
  Game& game_;
  int i_;
  // rules: STN-62
  // expect: stone: assuming
  std::vector<int>::iterator row_begin() {
    auto& r = game_.rows[i_];
    return r.begin();
  }
};
// rules: STN-62
// expect: not-stone: loans: compares 'game_.rows[*][*]' with 'game_.rows[*][*]', which are not known to be the same object
bool cmp_via(View& a, View& b) {
  auto x = a.row_begin();
  auto y = b.row_begin();
  return x == y;
}

// LC13: efter ett portanrop kan ett ägande fält vara tomt, också genom en flytt.
struct Port {
  virtual ~Port() = default;
  virtual void poke() = 0;
};
struct Svc {
  Port& port_;
  std::unique_ptr<int> u_;
  // rules: STN-62
  // expect: not-stone: loans: dereferences 'q', which may be empty
  int moved() {
    port_.poke();
    std::unique_ptr<int> q = std::move(u_);
    return *q;
  }
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"HOk::HOk", [] { std::string s = "ab"; HOk h(s); return h.v[0] == 'a' ? 0 : 1; }},
    {"two_spans", [] { std::vector<std::vector<int>> m{{1}}, n{{2}}; return two_spans(m, n) == 2 ? 0 : 1; }},
    {"call_spans_distinct", [] { std::vector<std::vector<int>> m{{1}}, n{{2}}; return call_spans_distinct(m, n) == 2 ? 0 : 1; }},
    {"View::row_begin", [] { Game g{{{4}}}; View v{g, 0}; return *v.row_begin() == 4 ? 0 : 1; }})
#endif
