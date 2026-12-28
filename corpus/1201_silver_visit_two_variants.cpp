// pork-args: --silver --no-warnings
// std-trust: builtin
// STN-40, SLV-25, [variant.visit]: std::visit(f, v, w) calls f with the
// held alternative of each variant. Each combination of alternatives is a
// call of the lambda; with a generic lambda, each is an instance.
#include <cassert>
#include <variant>

// rules: STN-40, SLV-25
// expect: silver: assuming
int combined(std::variant<int, short> v, std::variant<int, short> w) {
  int r = std::visit([](auto a, auto b) { return int(sizeof(a)) * 10 + int(sizeof(b)); }, v, w);
  assert(r == (v.index() == 0 ? 40 : 20) + (w.index() == 0 ? 4 : 2));
  return r;
}

// The order of the arguments is the order of the variants.
// rules: STN-40, SLV-25
// expect: stone: not silver: assertion 'r == (w.index() == 0 ? 40 : 20) + (v.index() == 0 ? 4 : 2)'
int order_kept(std::variant<int, short> v, std::variant<int, short> w) {
  int r = std::visit([](auto a, auto b) { return int(sizeof(a)) * 10 + int(sizeof(b)); }, v, w);
  assert(r == (w.index() == 0 ? 40 : 20) + (v.index() == 0 ? 4 : 2));
  return r;
}

// Every combination is checked: b may be 0 in any of them.
// rules: STN-40, SLV-25
// expect: stone: not silver: division by zero
int divides(std::variant<int, long> v, std::variant<short, int> w) {
  auto f = [](auto a, auto b) { return int(a) % 7 + 100 / int(b); };
  return std::visit(f, v, w);
}

// A lambda variable, writing the first variant's alternative.
// rules: STN-40, SLV-25
// expect: silver: assuming
int writes_first(std::variant<long, int> v, std::variant<short, int> w) {
  auto set = [](auto& a, auto b) { a = b; };
  std::visit(set, v, w);
  assert(std::visit([](auto a, auto b) { return long(a) == long(b); }, v, w));
  return 0;
}

// The same variant twice, written through both references.
// rules: STN-40
// expect: same_variant_twice: not-stone: loans: operands 'v' and 'v' of the call to 'std::visit' may be the same object
int same_variant_twice() {
  std::variant<int, long> v{2};
  auto f = [](auto& a, auto& b) {
    a = 1;
    b = 2;
    return 0;
  };
  return std::visit(f, v, v);
}
