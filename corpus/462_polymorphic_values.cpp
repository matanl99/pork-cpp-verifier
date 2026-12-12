// STN-50: an object of a polymorphic class may be a local variable, a
// temporary or a return value when the class has a virtual destructor (or is
// final) and its fields, also in its bases, are value types. Its dynamic type
// is its static type, so calls on it are ordinary calls and it reaches no port.
// A copy or move only from a local or temporary of exactly the class: from a
// derived object or through a reference it may slice, and is rejected.
// std-trust: builtin
#include <string>

struct Outline {
  int id = 0;
  // rules: STN-68
  // expect: stone
  virtual ~Outline() = default;
  // rules: STN-52
  // expect: stone
  virtual int corners() const { return 0; }
};

struct Tile : Outline {
  int side = 1;
  // rules: STN-52
  // expect: stone
  int corners() const override { return 4; }
};

struct Plain final {
  int v = 0;
  // rules: STN-52
  // expect: stone
  virtual int get() const { return v; }
};

// rules: STN-52
// expect: stone: assuming
int corners_of(const Outline& s) { return s.corners(); }

// rules: STN-50
// expect: stone: assuming
int local_tile() {
  Tile sq;
  sq.side = 3;
  return corners_of(sq) + sq.corners() + sq.side;
}

// rules: STN-50
// expect: stone
Tile make_tile(int side) {
  Tile sq;
  sq.side = side;
  return sq;
}

// rules: STN-50
// expect: stone: assuming
int temporary_tile() { return corners_of(Tile{}); }

// rules: STN-50
// expect: stone
int final_value() {
  Plain p;
  p.v = 2;
  const Plain q = p;
  return q.get();
}

// Counter cases.

// rules: STN-50
// expect: not-stone: copies an object of the polymorphic class Outline from one whose dynamic type may differ
int sliced() {
  const Tile sq;
  const Outline s = sq;
  return s.corners();
}

// rules: STN-50
// expect: not-stone: copies an object of the polymorphic class Outline from one whose dynamic type may differ
int copied_through_reference(const Outline& from) {
  const Outline s = from;
  return s.corners();
}

// rules: STN-50
// expect: not-stone: copies an object of the polymorphic class Outline from one whose dynamic type may differ
int assigned_from_derived() {
  Outline s;
  const Tile sq;
  s = sq;
  return s.corners();
}

// rules: STN-50
// expect: stone
int assigned_from_same(int id) {
  Outline s;
  const int before = s.id;
  Outline t;
  t.id = id;
  s = t;
  return before + s.id + s.corners();
}

struct NoVirtualDestructor {
  // rules: STN-52
  // expect: stone
  virtual int get() const { return 1; }
};

// rules: STN-50
// expect: not-stone: local variable 'n' has type NoVirtualDestructor
int without_virtual_destructor() {
  NoVirtualDestructor n;
  return n.get();
}

struct Sink {
  // rules: STN-68
  // expect: stone
  virtual ~Sink() = default;
  virtual void put(int) = 0;
};

struct Forwarder : Sink {
  Sink& next;
  // rules: STN-51
  // expect: stone
  explicit Forwarder(Sink& n) : next(n) {}
  // rules: STN-51
  // expect: stone: assuming
  void put(int x) override { next.put(x); }
};

// A port reference is not a value; a local with one is only a composition
// root when the port names a local of the same block (STN-188), not a parameter.
// rules: STN-50, STN-188
// expect: not-stone: local variable 'f' is no composition root
void forward_once(Sink& s) {
  Forwarder f(s);
  f.put(1);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"local_tile", [] { return local_tile() == 4 + 4 + 3 ? 0 : 1; }},
    {"make_tile", [] { return make_tile(5).side == 5 ? 0 : 1; }},
    {"temporary_tile", [] { return temporary_tile() == 4 ? 0 : 1; }},
    {"final_value", [] { return final_value() == 2 ? 0 : 1; }},
    {"assigned_from_same", [] { return assigned_from_same(6) == 6 ? 0 : 1; }});
#endif
