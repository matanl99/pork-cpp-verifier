// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-70, SLV-52: std::visit instantiates the visitor for every
// alternative. Without bounds, an instance the proof never enters is one
// for an alternative the variant never holds: it is not required to be
// reached. An instance the proof enters keeps SLV-52 for its statements.
#include <cassert>
#include <variant>
#include <vector>

// rules: SLV-52, SLV-70
// expect: silver: assuming
int known_int() {
  std::variant<int, long> v{2};
  int r = std::visit([](auto a) { return int(a) * 10; }, v);
  assert(r == 20);
  return r;
}

// rules: SLV-52, SLV-70
// expect: silver: assuming
int known_pair() {
  std::variant<int, long> x{3};
  std::variant<short, int> y{short(2)};
  return std::visit([](auto a, auto b) { return int(a) * 7 + int(b) * 5; }, x, y);
}

// The int instance is entered; its branch for a > 100 is dead code that
// could overflow.
// rules: SLV-52
// expect: stone: not silver (model limit): line 36 is never reached in the proof
int entered_instance_branch() {
  std::variant<int, long> v{2};
  return std::visit(
      [](auto a) {
        if (a > 100) return int(a) * 1000;
        return 1;
      },
      v);
}

// A parameter may hold either alternative: both instances are proved.
// rules: SLV-52
// expect: silver: assuming
long either(const std::variant<int, long>& v) {
  return std::visit([](auto a) { return long(a) / 2; }, v);
}
