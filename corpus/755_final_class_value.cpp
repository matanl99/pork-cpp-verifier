// STN-216: a final polymorphic class whose fields are values is a value:
// nothing derives from it, so it is never sliced and its calls are its own.
// std-trust: builtin

#include <optional>
#include <vector>

struct Shape {
  // rules: STN-216
  // expect: stone
  virtual ~Shape() = default;
  virtual double area() const = 0;
};

struct Square final : Shape {
  double side = 1;
  // rules: STN-216
  // expect: stone
  double area() const override { return side > 1e6 || side < -1e6 ? 0 : side * side; }
};

// rules: STN-216
// expect: stone
double area_of(Square s) { return s.area(); }

// rules: STN-216
// expect: stone
Square doubled(const Square& s) {
  Square d = s;
  d.side = s.side > 1e6 || s.side < -1e6 ? 0 : s.side * 2;
  return d;
}

// rules: STN-216
// expect: stone: assuming type std::allocator, type std::vector
double total(const std::vector<Square>& v) {
  double t = 0;
  for (const Square& q : v) {
    double a = q.area();
    if (t < 1e12 && a < 1e12) t += a;
  }
  return t;
}

struct Pair {
  Square left;
  Square right;
};

// rules: STN-216
// expect: stone
double left_area(Pair p) { return p.left.area(); }

// rules: STN-216
// expect: stone: assuming std::optional
double maybe_area(std::optional<Square> s) { return s ? s->area() : 0; }

struct Counter final : Shape {
  mutable int calls = 0;
  // rules: STN-216
  // expect: stone
  double area() const override { return 0; }
};

// rules: STN-216
// expect: not-stone: field 'calls' of Counter is mutable
double counted(Counter c) { return c.area(); }

struct Open : Shape {
  double r = 1;
  // rules: STN-216
  // expect: stone
  double area() const override { return r > 1e3 || r < -1e3 ? 0 : 3 * r * r; }
};

// rules: STN-216
// expect: not-stone: parameter 'o' has type Open (Open is polymorphic)
double open_area(Open o) { return o.area(); }

// Copying a final class into a base that is not final still slices.
// rules: STN-216, STN-50
// expect: not-stone: copies an object of the polymorphic class Open from one whose dynamic type may differ
double as_open(const Open& o) {
  Open copy = o;
  return copy.area();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"area_of", [] { Square s; s.side = 3; return area_of(s) == 9 ? 0 : 1; }},
               {"doubled", [] { Square s; s.side = 2; return doubled(s).area() == 16 ? 0 : 1; }},
               {"total", [] { std::vector<Square> v(3); return total(v) == 3 ? 0 : 1; }},
               {"left_area", [] { Pair p; p.left.side = 2; return left_area(p) == 4 ? 0 : 1; }},
               {"maybe_area", [] { return maybe_area(std::nullopt) == 0 ? 0 : 1; }})
#endif
