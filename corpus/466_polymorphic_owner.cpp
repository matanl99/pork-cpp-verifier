// STN-50, STN-69: std::unique_ptr<B> for a polymorphic base B with a
// virtual destructor, also in containers. The owned object is made as
// make_unique<D>() and converted to unique_ptr<B>; the conversion requires D
// to be a polymorphic value (value fields only, in it and its bases).
// Calls through the pointer and its destruction are dispatch assumptions.
// std-trust: builtin
#include <memory>
#include <vector>

struct Figure {
  // rules: STN-50
  // expect: stone
  virtual ~Figure() = default;
  virtual int corners() const = 0;
};

struct Triangle : Figure {
  // rules: STN-50
  // expect: stone
  int corners() const override { return 3; }
};

struct Polygon : Figure {
  int n = 0;
  // rules: STN-50
  // expect: stone
  explicit Polygon(int count) : n(count) {}
  // rules: STN-50
  // expect: stone
  int corners() const override { return n; }
};

// rules: STN-69
// expect: stone: assuming dispatch Figure::corners, dispatch Figure::~Figure
int single() {
  const std::unique_ptr<Figure> f = std::make_unique<Triangle>();
  return f->corners();
}

// rules: STN-69, STN-89
// expect: stone: assuming dispatch Figure::corners, dispatch Figure::~Figure, std::unique_ptr::operator->, type std::allocator, type std::default_delete, type std::unique_ptr, type std::vector; requires non-empty 'shapes[*]'
int all_corners(const std::vector<std::unique_ptr<Figure>>& shapes) {
  int sum = 0;
  for (const auto& s : shapes) sum += s->corners();
  return sum;
}

// rules: STN-69
// expect: stone: assuming
int built() {
  std::vector<std::unique_ptr<Figure>> shapes;
  shapes.push_back(std::make_unique<Triangle>());
  shapes.push_back(std::make_unique<Polygon>(5));
  return all_corners(shapes);
}

// Counter cases.

// A derived class with a reference field is an object type, not a
// polymorphic value: what it refers to lives outside the owned object.
struct Gauge {
  // rules: STN-50
  // expect: stone
  virtual ~Gauge() = default;
  virtual int read() const = 0;
};
struct Linked : Gauge {
  const int& source;
  // rules: STN-53
  // expect: stone
  explicit Linked(const int& s) : source(s) {}
  // rules: STN-53
  // expect: stone
  int read() const override { return source; }
};
struct Fixed : Gauge {
  // rules: STN-50
  // expect: stone
  int read() const override { return 4; }
};

// rules: STN-69
// expect: not-stone: converts std::unique_ptr<Linked> to std::unique_ptr<Gauge>
int linked_owner(const int& level) {
  const std::unique_ptr<Gauge> g = std::make_unique<Linked>(level);
  return g->read();
}

// unique_ptr<Linked> itself is no value type (Linked has a reference field).
// rules: STN-69
// expect: not-stone: expression of type
int linked_assigned(const int& level) {
  std::unique_ptr<Gauge> g = std::make_unique<Fixed>();
  g = std::make_unique<Linked>(level);
  return g->read();
}

// Without a virtual destructor, delete through the base is undefined.
struct Plain {
  // rules: STN-50
  // expect: stone
  virtual int value() const { return 1; }
};
struct Derived : Plain {
  // rules: STN-50
  // expect: stone
  int value() const override { return 2; }
};

// rules: STN-69
// expect: not-stone: template argument Plain of std::unique_ptr<Plain> is not a value type
int no_virtual_destructor() {
  const std::unique_ptr<Plain> p = std::make_unique<Derived>();
  return p->value();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"single", [] { return single() == 3 ? 0 : 1; }},
               {"built", [] { return built() == 8 ? 0 : 1; }});
#endif
