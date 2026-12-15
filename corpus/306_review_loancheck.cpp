// Falskt stone i lånemodellen (granskning av LoanCheck 2026-12-04, LC5, LC6,
// LC8, LC9): resultat utan sammanfattning, egna konstruktorer och egen
// operator= tappade lån.
#include <span>
#include <string>
#include <string_view>
#include <vector>

// LC5: en span eller iterator över en behållare av vyer lånar behållarens
// lagring, inte bara det elementen håller.
// rules: STN-62
// expect: not-stone: loans: changes 'names' while 'sp' borrows 'names[*]' and is used later
char span_over_views(std::string_view x) {
  std::vector<std::string_view> names;
  names.push_back(x);
  std::span<std::string_view> sp(names);
  names.push_back(x);
  return sp[0][0];
}

// rules: STN-62
// expect: not-stone: loans: changes 'names' while 'it' borrows 'names[*]' and is used later
char begin_of_views(std::string_view x) {
  std::vector<std::string_view> names;
  names.push_back(x);
  auto it = std::begin(names);
  names.push_back(x);
  return (*it)[0];
}

// rules: STN-62
// expect: stone: assuming
char span_read_only(std::string_view x) {
  std::vector<std::string_view> names;
  names.push_back(x);
  std::span<std::string_view> sp(names);
  return sp[0][0];
}

// LC6: resultatet av en egen konstruktor lånar vilket fält som helst i
// argumentet.
struct Names {
  std::vector<std::string_view> names;
  int n;
};
struct FirstV {
  std::string_view v;
  // rules: STN-62
  // expect: stone: assuming
  explicit FirstV(const Names& h) : v(h.names[0]) {}
};
// rules: STN-62
// expect: not-stone: loans: changes 'h.names' while 'f' borrows
char own_ctor(Names& h) {
  FirstV f(h);
  h.names.push_back("y");
  return f.v[0];
}
// The constructor's summary says what the object borrows (what h.names
// holds), and h.n is a scalar, which owns nothing (STN-193).
// rules: STN-62, STN-93, STN-193
// expect: stone: assuming
char own_ctor_other_field(Names& h) {
  FirstV f(h);
  h.n = 2;
  return f.v[0];
}

// LC8: en egen kopieringskonstruktor kan låna källans egen lagring.
struct Snap {
  std::string_view v;
  std::string own;
  // rules: STN-62
  // expect: stone: assuming
  explicit Snap(std::string s) : own(std::move(s)) {}
  // rules: STN-62
  // expect: stone: assuming
  Snap(const Snap& o) : v(o.own), own("y") {}
};
// rules: STN-62
// expect: not-stone: loans: changes 'a.own' while 'b' borrows 'a.own[*]'
char user_copy(std::string s) {
  Snap a(std::move(s));
  Snap b = a;
  a.own.append(100, 'x');
  return b.v[0];
}

// LC9: en egen operator= som lämnar ett vyfält orört.
struct T {
  std::string_view v;
  int n;
  // rules: STN-62
  // expect: stone: assuming
  T& operator=(const T& o) {
    n = o.n;
    return *this;
  }
};
// rules: STN-62
// expect: not-stone: loans: changes 'x' while 'p' borrows 'x[*]' and is used later
char keeps_binding(std::string& x, std::string_view y) {
  T p{x, 1};
  T q{y, 2};
  p = q;
  x.append(100, 'x');
  return p.v[0];
}
struct W {
  T t;
  int k;
};
// rules: STN-62
// expect: not-stone: loans: changes 'x' while 'w' borrows 'x[*]' and is used later
char keeps_binding_field(std::string& x, std::string_view y) {
  W w{{x, 1}, 0};
  T q{y, 2};
  w.t = q;
  x.append(100, 'x');
  return w.t.v[0];
}

// Standardtilldelning ersätter fortfarande lånen.
struct D {
  std::string_view v;
  int n;
};
// rules: STN-62
// expect: stone: assuming
char default_assign_replaces(std::string& x, std::string_view y) {
  D p{x, 1};
  D q{y, 2};
  p = q;
  x.append(100, 'x');
  return p.v[0];
}

// The loans a constructor gives the object through a base, a delegating
// constructor or its body are in its summary too.
struct Text {
  std::string_view v;
  // rules: STN-93
  // expect: stone: assuming
  explicit Text(std::string_view x) : v(x) {}
};
struct Titled : Text {
  // rules: STN-93
  // expect: stone: assuming
  explicit Titled(const Names& h) : Text(h.names[0]) {}
};
struct Labelled {
  std::string_view v;
  // rules: STN-93
  // expect: stone: assuming
  explicit Labelled(const std::string& s) : Labelled(std::string_view(s), 0) {}
  // rules: STN-93
  // expect: stone: assuming
  Labelled(std::string_view x, int) : v(x) {}
};
struct Later {
  std::string_view v;
  // rules: STN-93
  // expect: stone: assuming
  explicit Later(const std::string& s) { v = s; }
};
// rules: STN-62, STN-93
// expect: stone: assuming
char base_other_field(Names& h) {
  if (h.names.empty()) return 0;
  Titled t(h);
  h.n = 2;
  return t.v[0];
}
// rules: STN-62, STN-93
// expect: not-stone: loans: changes 'h.names' while 't' borrows
char base_changed(Names& h) {
  Titled t(h);
  h.names.clear();
  return t.v[0];
}
// rules: STN-62, STN-93
// expect: not-stone: loans: changes 's' while 'l' borrows 's[*]'
char delegating_changed(std::string& s) {
  Labelled l(s);
  s.append(100, 'x');
  return l.v.empty() ? 0 : l.v[0];
}
// rules: STN-62, STN-93
// expect: not-stone: loans: changes 's' while 'l' borrows 's[*]'
char body_changed(std::string& s) {
  Later l(s);
  s.append(100, 'x');
  return l.v.empty() ? 0 : l.v[0];
}
// rules: STN-62, STN-93
// expect: stone: assuming
char other_string_changed(std::string& s, std::string& u) {
  Later l(s);
  u.append(100, 'x');
  return l.v.empty() ? 0 : l.v[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"span_read_only", [] { return span_read_only("ab") == 'a' ? 0 : 1; }},
    {"FirstV::FirstV", [] { Names h{{"q"}, 0}; FirstV f(h); return f.v[0] == 'q' ? 0 : 1; }},
    {"Snap::Snap@75", [] { Snap a(std::string("abc")); return a.own.size() == 3 ? 0 : 1; }},
    {"Snap::Snap@78", [] { Snap a(std::string("abc")); Snap b = a; return b.v[0] == 'a' ? 0 : 1; }},
    {"T::operator=", [] { T p{"a", 1}; T q{"b", 2}; p = q; return p.n == 2 ? 0 : 1; }},
    {"default_assign_replaces", [] { std::string x = "x"; return default_assign_replaces(x, "y") == 'y' ? 0 : 1; }},
    {"own_ctor_other_field", [] { Names h{{"q"}, 0}; return own_ctor_other_field(h) == 'q' ? 0 : 1; }},
    {"base_other_field", [] { Names h{{"q"}, 0}; return base_other_field(h) == 'q' ? 0 : 1; }},
    {"base_changed", [] { Names h{{"q"}, 0}; return base_changed(h) == 'q' ? 0 : 1; }},
    {"delegating_changed", [] { std::string s = "q"; return delegating_changed(s) == 'q' ? 0 : 1; }},
    {"body_changed", [] { std::string s = "q"; return body_changed(s) == 'q' ? 0 : 1; }},
    {"other_string_changed", [] { std::string s = "q", u = "u"; return other_string_changed(s, u) == 'q' ? 0 : 1; }})
#endif
