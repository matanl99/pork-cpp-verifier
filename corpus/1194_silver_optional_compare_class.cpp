// pork-args: --silver
#include <cassert>
#include <optional>
#include <type_traits>
#include <variant>

// [optional.comp.with.t], [optional.relops]: o == v and o == q compare the
// values with the class's own operator== (SLV-139, as for a container's
// key), not as a C struct. A visit over a generic lambda calls each
// instantiation; a branch of an alternative the variant never holds is
// named, not the line that runs.

struct P {
  int k;
  int p;
  // rules: SLV-2
  // expect: silver
  friend bool operator==(const P&, const P&) = default;
};

// Equality by k only: the program's operator== decides, not the bytes.
struct K {
  int k;
  int tag;
  // rules: SLV-139
  // expect: silver
  bool operator==(const K& o) const { return k == o.k; }
};

// rules: SLV-22, SLV-139
// expect: silver: assuming
bool optional_equals_value() {
  std::optional<P> o{P{3, 30}};
  assert(o == P{3, 30});
  return true;
}

// rules: SLV-22, SLV-139
// expect: silver: assuming
bool optional_differs_from_value() {
  std::optional<P> o{P{3, 30}};
  assert(o != P{3, 31});
  return true;
}

// rules: SLV-22, SLV-139
// expect: stone: not silver (error): assertion 'o == P{3, 31}'
bool optional_wrongly_equal() {
  std::optional<P> o{P{3, 30}};
  assert(o == P{3, 31});
  return true;
}

// rules: SLV-22, SLV-139
// expect: silver: assuming
bool two_optionals() {
  std::optional<P> o{P{3, 30}};
  std::optional<P> q{P{3, 30}};
  std::optional<P> none;
  assert(o == q);
  assert(o != none);
  assert(!(none == o));
  return true;
}

// rules: SLV-22, SLV-139
// expect: silver: assuming
bool value_on_the_left() {
  std::optional<P> o{P{3, 30}};
  assert(P{3, 30} == o);
  return true;
}

// rules: SLV-22, SLV-139
// expect: silver: assuming
bool own_operator_decides() {
  std::optional<K> o{K{3, 1}};
  assert(o == K{3, 2});
  return true;
}

// rules: SLV-22, SLV-139
// expect: silver: assuming
bool empty_is_not_equal() {
  std::optional<P> o;
  assert(o != P{0, 0});
  return true;
}

// The variant holds the int: the double branch at line 97 is never run.
// std::visit's instance for double is never entered, and SLV-70 does not
// require it to be.
// rules: SLV-22, SLV-70
// expect: silver: assuming
int visit_names_the_dead_branch() {
  std::variant<int, double> v{3};
  return std::visit([](const auto& a) -> int {
    if constexpr (std::is_same_v<std::decay_t<decltype(a)>, int>) return a;
    else return static_cast<int>(a);
  }, v);
}

// Both instances are entered, and neither reaches the scaled return, which
// could overflow: the line is named.
// rules: SLV-52
// expect: stone: not silver (model limit): line 111 is never reached
int visit_names_a_dead_line(bool wide) {
  std::variant<int, long> v{3};
  if (wide) v = 4L;
  return std::visit([](const auto& a) -> int {
    if (a > 100) return static_cast<int>(a * 30000000);
    return static_cast<int>(a);
  }, v);
}
