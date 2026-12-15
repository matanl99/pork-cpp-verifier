#include "shapes.hpp"

// rules: STN-115, STN-52
// expect: stone: assuming dispatch
unsigned read(const Port& p) { return p.get(); }

// rules: STN-115, STN-52
// expect: stone: assuming dispatch
unsigned read_twice(const Port& p) {
  const unsigned first = read(p);
  return first + p.get();
}

// Does not call anything on the object.
// rules: STN-115
// expect: stone
unsigned size_only(const Port& p) { return sizeof(p) > 0 ? 1u : 0u; }

// rules: STN-115, STN-52
// expect: stone: assuming dispatch Observer::notify
unsigned tell(const Port& p, Observer& o) {
  o.notify(p);
  return 0;
}

// A cycle between two functions, neither calls get().
// rules: STN-115
// expect: stone
unsigned ping(const Port& p, unsigned n) { return n == 0 ? 0 : pong(p, n - 1); }

// rules: STN-115
// expect: stone
unsigned pong(const Port& p, unsigned n) { return n == 0 ? 1 : ping(p, n - 1); }

// rules: STN-52
// expect: stone
unsigned Counted::get() const { return cached + 1; }

// rules: STN-52
// expect: stone: assuming dispatch Layered::base
unsigned Layered::get() const { return base() + 1; }

// rules: STN-52
// expect: stone: assuming dispatch
unsigned Member::helper() const { return get(); }
