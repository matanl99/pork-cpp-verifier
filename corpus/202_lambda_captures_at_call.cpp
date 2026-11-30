// Vid anropet av en lambda (STN-125) gäller dess sammanfattning det
// fångsterna betecknar hos anroparen: ett krav på att `p` inte är tom, en
// skrivning genom `[&v]`, ett lån in i `v` som lambdan returnerar, en
// `reset()` som tömmer `p`. Kravet på fångstfältets mål prövas mot `p`.
// Hittat i en granskning (testsamlingen, false_stone_lambda_captured_empty).
#include <memory>
#include <vector>

struct Item {
  unsigned n;
};
using P = std::unique_ptr<Item>;
struct H {
  P p;
  unsigned k = 0;
};

// rules: STN-125, STN-89
// expect: not-stone: loans: passes 'p', which may be empty, to
unsigned capture_ref() {
  const P p;
  const auto f = [&p]() { return p->n; };
  return f();
}

// rules: STN-125, STN-89
// expect: not-stone: loans: passes 'p', which may be empty, to
unsigned default_capture_ref() {
  const P p;
  const auto f = [&]() { return p->n; };
  return f();
}

// rules: STN-125, STN-89
// expect: not-stone: loans: passes 'h.p', which may be empty, to
unsigned field_of_captured() {
  const H h;
  const auto f = [&h]() { return h.p->n; };
  return f();
}

// rules: STN-125, STN-89
// expect: not-stone: loans: passes 'v[*]', which may be empty, to
unsigned vector_elem(std::vector<P>& v) {
  v.emplace_back();
  const auto f = [&v]() { return v.back()->n; };
  return f();
}

// rules: STN-125, STN-89
// expect: not-stone: loans: passes 'p', which may be empty, to
unsigned two_calls_reset_between() {
  P p = std::make_unique<Item>(Item{1});
  const auto f = [&p]() { return p->n; };
  const unsigned a = f();
  p.reset();
  return a + f();
}

// Kravet gäller parametern: anroparen prövas mot det.
// rules: STN-125, STN-89
// expect: stone: assuming std::unique_ptr::operator->, type std::unique_ptr; requires non-empty 'q'
unsigned outer_with_param(const P& q) {
  const auto f = [&q]() { return q->n; };
  return f();
}

// rules: STN-125, STN-89
// expect: not-stone: loans: passes 'e', which may be empty, to 'outer_with_param'
unsigned call_outer_empty() {
  const P e;
  return outer_with_param(e);
}

// rules: STN-125, STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
unsigned write_through(std::vector<unsigned>& v) {
  const auto f = [&v]() {
    v.clear();
    v.shrink_to_fit();
  };
  const unsigned& r = v[0];
  f();
  return r;
}

// rules: STN-125, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
unsigned exit_empty() {
  P p = std::make_unique<Item>(Item{1});
  const auto f = [&p]() { p.reset(); };
  f();
  return p->n;
}

// --- Godkänns ---

// rules: STN-125, STN-89
// expect: stone: assuming
unsigned guarded_in_lambda() {
  const P p;
  const auto f = [&p]() { return p ? p->n : 0u; };
  return f();
}

// rules: STN-125, STN-89
// expect: stone: assuming
unsigned nonempty() {
  const P p = std::make_unique<Item>(Item{1});
  const auto f = [&p]() { return p->n; };
  return f();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
namespace {
std::vector<P> g_v;
std::vector<unsigned> g_u{1, 2};
}  // namespace
PORK_RUN_CASES(
    {"capture_ref", [] { return static_cast<int>(capture_ref() > 100u); }},
    {"default_capture_ref", [] { return static_cast<int>(default_capture_ref() > 100u); }},
    {"field_of_captured", [] { return static_cast<int>(field_of_captured() > 100u); }},
    {"vector_elem", [] { return static_cast<int>(vector_elem(g_v) > 100u); }},
    {"two_calls_reset_between", [] { return static_cast<int>(two_calls_reset_between() > 100u); }},
    {"call_outer_empty", [] { return static_cast<int>(call_outer_empty() > 100u); }},
    {"write_through", [] { return static_cast<int>(write_through(g_u) > 100u); }},
    {"exit_empty", [] { return static_cast<int>(exit_empty() > 100u); }},
    {"guarded_in_lambda", [] { return static_cast<int>(guarded_in_lambda() != 0u); }},
    {"nonempty", [] { return static_cast<int>(nonempty() != 1u); }})
#endif
