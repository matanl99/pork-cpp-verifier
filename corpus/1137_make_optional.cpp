// STN-25, STN-62: std::make_optional(v) is optional<decay_t<T>>(v) and
// std::make_optional<T>(args...) is optional<T>(in_place, args...)
// ([optional.specalg]). It is in the built-in trust as std::make_pair and
// std::make_tuple are, and builds its value from its arguments as the
// constructor does: the argument counts as a read unless code of the
// program it reaches may write it, and what a view argument borrows goes
// into the result.

// std-trust: builtin

#include <optional>
#include <string>
#include <string_view>

struct Point {
  int x;
  int y;
};

// rules: STN-25
// expect: stone: assuming
int value_form() {
  auto p = std::make_optional(Point{1, 2});
  return p.value().x;
}

// rules: STN-25
// expect: stone: assuming
int in_place_form() {
  auto p = std::make_optional<Point>(3, 4);
  return p->y;
}

// The argument is read next to another read of a.
// rules: STN-25
// expect: stone: assuming
int read_twice(int a) { return a + *std::make_optional(a); }

// A view argument's loan goes into the result: returning it is fine while
// the string outlives the call, and not when the string is a local.
// rules: STN-62
// expect: stone: assuming
std::optional<std::string_view> keep(const std::string& s) { return std::make_optional(std::string_view(s)); }

// rules: STN-62
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
std::optional<std::string_view> escape() {
  std::string s = "abc";
  return std::make_optional(std::string_view(s));
}

// A constructor of the program's own that writes its argument: the call
// modifies a, which the expression also reads.
struct Bump {
  int v;
  // rules: STN-25
  // expect: stone
  explicit Bump(int& r) : v(r) { ++r; }
};

// rules: STN-25
// expect: not-stone: side effect inside expression: call to 'std::make_optional<Bump, int &>' modifies its arguments
int bump(int a) { return a + std::make_optional<Bump>(a)->v; }
