// pork-args: --silver
// std-trust: builtin
//
// SLV-25: std::get_if<A>(&v) read at once, `*std::get_if<A>(&v)` or
// `std::get_if<A>(&v)->m`, is the alternative after a test that v holds
// it; emplace<A>(x) and emplace<I>(x) make x the alternative
// ([variant.get], [variant.mod]).

#include <cassert>
#include <variant>

struct Point { int x; int y; };
using Number = std::variant<int, double>;
using Shape = std::variant<int, Point>;

// rules: SLV-25
// expect: silver: assuming
int held_int(const Number& n) {
  if (!std::holds_alternative<int>(n)) return 0;
  return *std::get_if<int>(&n);
}

// rules: SLV-25
// expect: silver: assuming
int by_index(const Number& n) { return n.index() == 0 ? *std::get_if<0>(&n) : 0; }

// rules: SLV-25
// expect: silver: assuming
int after_emplace(const Number& n) {
  Number m = n;
  m.emplace<int>(3);
  return *std::get_if<int>(&m);
}

// rules: SLV-25
// expect: silver: assuming
int field_of_point(const Shape& s) {
  if (!std::holds_alternative<Point>(s)) return 0;
  return std::get_if<Point>(&s)->y;
}

// rules: SLV-25
// expect: stone: not silver (error): assertion
int emplace_sets_the_index(const Number& n) {
  Number m = n;
  m.emplace<1>(2.5);
  assert(m.index() == 0);
  return 0;
}
