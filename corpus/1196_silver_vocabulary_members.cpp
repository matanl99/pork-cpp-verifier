// pork-args: --silver --no-warnings
// std-trust: builtin
//
// SLV-48 family: members of the vocabulary types that Silver translates as
// the free functions they mirror.
#include <cassert>
#include <expected>
#include <optional>
#include <utility>
#include <variant>

// [optional.swap]: o.swap(p) exchanges the two, as std::swap(o, p).
// rules: SLV-177
// expect: silver: assuming
int optional_member_swap() {
  std::optional<int> o{1};
  std::optional<int> p;
  o.swap(p);
  assert(!o.has_value() && *p == 1);
  return *p;
}

// rules: SLV-177
// expect: stone: not silver: assertion '*o == 1'
int optional_member_swap_wrong() {
  std::optional<int> o{1};
  std::optional<int> p{2};
  o.swap(p);
  assert(*o == 1);
  return *o;
}

// [variant.swap]: v.swap(w), as std::swap(v, w).
// rules: SLV-177
// expect: silver: assuming
int variant_member_swap() {
  std::variant<int, long> v{1};
  std::variant<int, long> w{2L};
  v.swap(w);
  assert(v.index() == 1 && std::get<0>(w) == 1);
  return std::get<0>(w);
}

// rules: SLV-177
// expect: stone: not silver: assertion 'v.index() == 0'
int variant_member_swap_wrong() {
  std::variant<int, long> v{1};
  std::variant<int, long> w{2L};
  v.swap(w);
  assert(v.index() == 0);
  return 0;
}

// [variant.get]: get_if is null exactly when v holds another alternative,
// so as a test it is holds_alternative.
// rules: SLV-25
// expect: silver: assuming
int get_if_tests() {
  std::variant<int, long> v{1};
  assert(std::get_if<int>(&v) != nullptr);
  assert(std::get_if<long>(&v) == nullptr);
  assert(!std::get_if<1>(&v));
  return 0;
}

// rules: SLV-25
// expect: stone: not silver: assertion 'std::get_if<long>(&v) != nullptr'
int get_if_test_wrong(bool b) {
  std::variant<int, long> v{1};
  if (b) v = 3L;
  assert(std::get_if<long>(&v) != nullptr);
  return 0;
}

// [variant.ctor]: in_place_index and in_place_type name the alternative; a
// converting value makes the alternative overload resolution chooses.
// rules: SLV-25
// expect: silver: assuming
int variant_constructors() {
  std::variant<int, long> a{std::in_place_index<1>, 5};
  std::variant<int, long> b{std::in_place_type<long>, 7};
  std::variant<long, double> c{3};
  assert(a.index() == 1 && std::get<1>(a) == 5);
  assert(std::get<long>(b) == 7);
  assert(c.index() == 0 && std::get<long>(c) == 3);
  return 0;
}

// int to double narrows, so {3} makes the long ([variant.ctor]/14).
// rules: SLV-25
// expect: stone: not silver: assertion 'c.index() == 1'
int variant_converting_wrong() {
  std::variant<long, double> c{3};
  assert(c.index() == 1);
  return 0;
}

// [expected.object.cons]: the unexpect and in_place tags.
// rules: SLV-113
// expect: silver: assuming
int expected_tags() {
  std::expected<int, int> e{std::unexpect, 5};
  std::expected<int, int> v{std::in_place, 3};
  std::expected<void, int> w{std::unexpect, 2};
  assert(!e.has_value() && e.error() == 5);
  assert(*v == 3);
  assert(!w && w.error() == 2);
  return *v;
}

// rules: SLV-113
// expect: stone: not silver: precondition of 'std::expected::operator*': has_value()
int expected_unexpect_read() {
  std::expected<int, int> e{std::unexpect, 5};
  return *e;
}

// [expected.object.eq]: with another expected, a value, an unexpected.
// rules: SLV-113
// expect: silver: assuming
int expected_compare() {
  std::expected<int, int> x{3};
  std::expected<int, int> y{3};
  std::expected<int, int> z{std::unexpect, 3};
  assert(x == 3 && x != 4 && 3 == x);
  assert(x == y && x != z);
  assert(z == std::unexpected(3) && z != 3);
  return 0;
}

// rules: SLV-113
// expect: stone: not silver: assertion 'x == std::unexpected(k)'
int expected_compare_wrong(int k) {
  std::expected<int, int> x{k};
  assert(x == std::unexpected(k));
  return 0;
}

// [optional.monadic]
// rules: SLV-23
// expect: silver: assuming
int optional_monadic(bool b) {
  std::optional<int> o;
  if (b) o = 3;
  auto doubled = o.transform([](int x) { return x * 2; });
  auto kept = o.and_then([](int x) { return x > 2 ? std::optional<long>{x} : std::nullopt; });
  auto filled = o.or_else([] { return std::optional<int>{9}; });
  assert(doubled.has_value() == b && kept.has_value() == b);
  assert(*filled == (b ? 3 : 9));
  return *filled;
}

// f runs only with a value, and there its division is checked.
// rules: SLV-23
// expect: stone: not silver: division by zero
int optional_transform_divides(bool b) {
  std::optional<int> o;
  if (b) o = 3;
  auto r = o.transform([](int x) { return 10 / (x - 3); });
  return r ? *r : 0;
}

// [expected.object.monadic]
// rules: SLV-113
// expect: silver: assuming
int expected_monadic(bool b) {
  std::expected<int, int> e{4};
  if (b) e = std::unexpected(2);
  auto next = e.transform([](int x) { return x + 1; });
  auto scaled = e.transform_error([](int x) { return x * 10L; });
  auto fixed = e.or_else([](int x) { return std::expected<int, int>{x + 1}; });
  assert(next.has_value() != b);
  assert(b ? scaled.error() == 20 : *scaled == 4);
  assert(*fixed == (b ? 3 : 4));
  assert(e.error_or(7) == (b ? 2 : 7));
  return *fixed;
}

// rules: SLV-113
// expect: stone: not silver: assertion '!r'
int expected_and_then_wrong() {
  std::expected<int, int> e{4};
  auto r = e.and_then([](int x) { return std::expected<int, int>{x}; });
  assert(!r);
  return 0;
}

// [variant.status]: no alternative here can throw while it is made.
// rules: SLV-25
// expect: silver: assuming
int variant_never_valueless(bool b) {
  std::variant<int, long> v{1};
  if (b) v = 2L;
  assert(!v.valueless_by_exception());
  return 0;
}

// [optional.relops], [optional.nullops], [optional.comp.with.t]
// rules: SLV-23
// expect: silver: assuming
int optional_order() {
  std::optional<int> o{1};
  std::optional<int> e;
  assert(o < 2 && 0 < o && e < 0 && e < o && o > e && o >= 1);
  assert(e <= e && !(e < e) && o > std::nullopt && !(e > std::nullopt));
  return 0;
}

// rules: SLV-23
// expect: stone: not silver: assertion 'e > 0'
int optional_empty_is_less() {
  std::optional<int> e;
  assert(e > 0);
  return 0;
}

// [variant.relops]: the index first, then the alternative.
// rules: SLV-25
// expect: silver: assuming
int variant_order() {
  std::variant<int, long> v{1};
  std::variant<int, long> w{1};
  std::variant<int, long> z{0L};
  assert(v == w && v != z && v < z && z > w && v <= w && z >= v);
  return 0;
}

// rules: SLV-25
// expect: stone: not silver: assertion 'z < v'
int variant_index_orders_first() {
  std::variant<int, long> v{5};
  std::variant<int, long> z{0L};
  assert(z < v);
  return 0;
}

// A class alternative, even a trivially copyable one, may have a
// constructor that throws, and an emplace that throws may leave the variant
// without a value ([variant.mod]); only scalar alternatives rule it out.
struct MayThrow {
  int x;
  // rules: SLV-25
  // expect: silver
  explicit MayThrow(int v) : x(v) {}
};
// rules: SLV-25
// expect: stone: not silver (not supported yet): Silver does not handle std::variant::valueless_by_exception with an alternative that is not a scalar
int variant_class_may_be_valueless() {
  std::variant<int, MayThrow> v{3};
  return v.valueless_by_exception() ? 1 : 0;
}
