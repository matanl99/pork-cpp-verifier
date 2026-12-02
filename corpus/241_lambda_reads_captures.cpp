// STN-139: en lambda som bara läser det den fångar med referens lagrar inga lån
// där. Lambdans sammanfattning visar det: en skrivning till en fångad variabel,
// genom en pekare eller i closure-objektet gör sammanfattningen okänd eller
// syns i den, och då gäller STN-116 som förut.

#include <span>
#include <utility>
#include <vector>

struct View {
  std::span<const unsigned> s;
};

// Lambdan läser w och v; w lånar inte v efteråt.
// rules: STN-139, STN-116
// expect: stone: assuming
unsigned reads_only(std::vector<unsigned>& v, const std::vector<unsigned>& u) {
  View w{u};
  auto f = [&w, &v] { return w.s.size() + v.size(); };
  unsigned n = static_cast<unsigned>(f());
  v.push_back(1u);
  return n + (w.s.empty() ? 0u : w.s[0]);
}

// Lambdan läser en fångad vy och ett element; w får inget nytt lån.
// rules: STN-139
// expect: stone: assuming
unsigned reads_element(std::vector<unsigned>& v, const std::vector<unsigned>& u) {
  View w{u};
  auto f = [&w, &v] { return v.empty() || w.s.empty() ? 0u : v[0] + w.s[0]; };
  unsigned n = f();
  v.clear();
  return n + static_cast<unsigned>(w.s.size());
}

// En lambda som skriver w lagrar fortfarande lånet (STN-116).
// rules: STN-139, STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned writes(std::vector<unsigned>& v) {
  View w{};
  auto f = [&w, &v] { w.s = v; };
  f();
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// rules: STN-139
// expect: stone: assuming
void assign(View& w, const std::vector<unsigned>& v) { w.s = v; }

// Skrivningen sker i en anropad funktion: sammanfattningen ser den.
// rules: STN-139, STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned writes_through_call(std::vector<unsigned>& v) {
  View w{};
  auto f = [&w, &v] { assign(w, v); };
  f();
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// En inre lambda som skriver w.
// rules: STN-139, STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned writes_in_inner_lambda(std::vector<unsigned>& v) {
  View w{};
  auto f = [&w, &v] {
    auto g = [&w, &v] { w.s = v; };
    g();
  };
  f();
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// Skrivning genom en fångad pekare till w: en pekarfångst avvisas redan.
// rules: STN-139
// expect: not-stone: lambda captures 'p' of type View *
unsigned writes_through_pointer(std::vector<unsigned>& v) {
  View w{};
  View* p = &w;
  auto f = [&p, &v] { p->s = v; };
  f();
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

struct Holder {
  View w;
  // rules: STN-139
  // expect: stone: assuming
  void set(const std::vector<unsigned>& v) { w.s = v; }
};

// Skrivning genom en icke-const metod på det lambdan fångar.
// rules: STN-139, STN-116
// expect: not-stone: loans: changes 'v' while 'h' borrows 'v[*]' and is used later
unsigned writes_through_method(std::vector<unsigned>& v) {
  Holder h{};
  auto f = [&h, &v] { h.set(v); };
  f();
  v.push_back(1u);
  return h.w.s.empty() ? 0u : h.w.s[0];
}

// std::swap byter in en vy av v i w.
// rules: STN-139, STN-116
// expect: not-stone: loans: changes 'v' while 'w' borrows 'v[*]' and is used later
unsigned writes_by_swap(std::vector<unsigned>& v) {
  View w{};
  View x{v};
  auto f = [&w, &x] { std::swap(w, x); };
  f();
  v.push_back(1u);
  return w.s.empty() ? 0u : w.s[0];
}

// Skrivning i ett element i en fångad vektor.
// rules: STN-139, STN-116
// expect: not-stone: loans: changes 'v' while 'ws' borrows 'v[*]' and is used later
unsigned writes_element(std::vector<unsigned>& v) {
  std::vector<View> ws;
  ws.emplace_back();
  auto f = [&ws, &v] { ws[0].s = v; };
  f();
  v.push_back(1u);
  return ws[0].s.empty() ? 0u : ws[0].s[0];
}

// En generisk lambda som bara läser.
// rules: STN-139
// expect: stone: assuming
unsigned generic_reads(std::vector<unsigned>& v, const std::vector<unsigned>& u) {
  View w{u};
  auto f = [&w, &v](auto k) { return w.s.size() + v.size() + k; };
  unsigned n = static_cast<unsigned>(f(1u));
  v.push_back(1u);
  return n + (w.s.empty() ? 0u : w.s[0]);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"reads_only", [] { std::vector<unsigned> v{1u}; std::vector<unsigned> u{5u}; return reads_only(v, u) == 7u ? 0 : 1; }},
    {"reads_element", [] { std::vector<unsigned> v{1u}; std::vector<unsigned> u{5u}; return reads_element(v, u) == 7u ? 0 : 1; }},
    {"writes", [] { std::vector<unsigned> v{1u}; return writes(v) == 1u ? 0 : 1; }},
    {"writes_through_call", [] { std::vector<unsigned> v{1u}; return writes_through_call(v) == 1u ? 0 : 1; }},
    {"writes_in_inner_lambda", [] { std::vector<unsigned> v{1u}; return writes_in_inner_lambda(v) == 1u ? 0 : 1; }},
    {"writes_through_method", [] { std::vector<unsigned> v{1u}; return writes_through_method(v) == 1u ? 0 : 1; }},
    {"writes_by_swap", [] { std::vector<unsigned> v{1u}; return writes_by_swap(v) == 1u ? 0 : 1; }},
    {"writes_element", [] { std::vector<unsigned> v{1u}; return writes_element(v) == 1u ? 0 : 1; }},
    {"generic_reads", [] { std::vector<unsigned> v{1u}; std::vector<unsigned> u{5u}; return generic_reads(v, u) == 8u ? 0 : 1; }})
#endif
