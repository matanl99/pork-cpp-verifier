// STN-21, STN-2: a const method of a base class called through a std
// accessor (`o->read()`, `(*o).read()`, `v[0].read()`) only reads the
// accessor's object, as a method of the class itself does: the base is
// part of the object. std::shared_ptr's get() and use_count() are such
// methods (of its base in libstdc++). A non-const method of the base stays a
// call that may modify.
// std-trust: builtin
#include <memory>
#include <optional>
#include <vector>

struct Gauge {
  int level = 1;
  // rules: STN-21
  // expect: stone
  int read() const { return level; }
  // rules: STN-21
  // expect: stone
  int raise() {
    level += 1;
    return level;
  }
};
struct Meter : Gauge {
  int scale = 2;
};
struct Cell {
  int value = 7;
};

// rules: STN-21
// expect: stone: assuming
int through_arrow(std::optional<Meter>& c) { return c->read(); }

// rules: STN-21
// expect: stone: assuming
int through_star(std::optional<Meter>& c) { return (*c).read(); }

// rules: STN-21
// expect: stone: assuming
int shared_get(std::optional<std::shared_ptr<Cell>>& c) {
  const Cell* p = c->get();
  return p != nullptr ? p->value : 0;
}

// rules: STN-21
// expect: stone: assuming
int shared_count(std::optional<std::shared_ptr<Cell>>& c) { return static_cast<int>(c->use_count()); }

// rules: STN-21
// expect: stone: assuming
int element_next_to_size(std::vector<Meter>& v) { return v[0].read() + static_cast<int>(v.size()); }

// The only call with a side effect: allowed, as without the base.
// rules: STN-21
// expect: stone: assuming
int raise_alone(std::optional<Meter>& c) { return c->raise(); }

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Gauge::raise' modifies its arguments (two calls with side effects in one expression
int read_next_to_raise(std::optional<Meter>& c) { return c->read() + c->raise(); }

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Gauge::raise' modifies its arguments (two calls with side effects in one expression
int two_raises(std::optional<Meter>& c) { return c->raise() + c->raise(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"through_arrow", [] { std::optional<Meter> c{Meter{}}; return through_arrow(c) == 1 ? 0 : 1; }},
    {"through_star", [] { std::optional<Meter> c{Meter{}}; return through_star(c) == 1 ? 0 : 1; }},
    {"shared_get", [] { std::optional<std::shared_ptr<Cell>> c{std::make_shared<Cell>()}; return shared_get(c) == 7 ? 0 : 1; }},
    {"shared_count", [] { std::optional<std::shared_ptr<Cell>> c{std::make_shared<Cell>()}; return shared_count(c) == 1 ? 0 : 1; }},
    {"element_next_to_size", [] { std::vector<Meter> v(2); return element_next_to_size(v) == 3 ? 0 : 1; }},
    {"raise_alone", [] { std::optional<Meter> c{Meter{}}; return raise_alone(c) == 2 ? 0 : 1; }},
    {"read_next_to_raise", [] { std::optional<Meter> c{Meter{}}; return read_next_to_raise(c) > 0 ? 0 : 1; }},
    {"two_raises", [] { std::optional<Meter> c{Meter{}}; return two_raises(c) == 5 ? 0 : 1; }})
#endif
