// STN-89: a static_cast or a functional cast from one pointer type to
// another keeps a null pointer null and any other pointer non-null
// ([conv.ptr]/3, [expr.static.cast]/11 and /14), so its result is null
// exactly when its operand is. dynamic_cast stays "may be null".
// std-trust: builtin
#include <array>

using Slot = std::array<int, 4>::iterator;

struct Base {
  int v;
};
struct Derived : Base {
  int w;
};

// begin() is not null, nor is its cast.
// rules: STN-89, STN-167
// expect: stone: assuming
int deref_cast_of_begin(std::array<int, 4>& a) {
  Slot p = static_cast<Slot>(a.begin());
  return *p;
}

// rules: STN-89, STN-167
// expect: stone: assuming
int deref_functional_cast(std::array<int, 4>& a) {
  Slot p = Slot(a.begin());
  return *p;
}

// A step after the cast (STN-39) is checked as a dereference is.
// rules: STN-89, STN-167
// expect: stone: assuming
int step_cast_of_begin(std::array<int, 4>& a) {
  Slot p = static_cast<Slot>(a.begin());
  ++p;
  return p == a.end() ? 0 : 1;
}

// To a base: the address of an object is not null.
// rules: STN-89
// expect: stone
int base_of_object(Derived& d) {
  Base* b = static_cast<Base*>(&d);
  return b->v;
}

// The cast of a null pointer is null.
// rules: STN-89, STN-167
// expect: not-stone: loans: dereferences 'p', which may be null
int deref_cast_of_null() {
  Slot p = static_cast<Slot>(nullptr);
  return *p;
}

// A parameter that is cast keeps its requirement.
// rules: STN-112, STN-89
// expect: stone: requires non-null 'q'
int deref_cast_of_parameter(int* q) {
  const int* r = static_cast<const int*>(q);
  return *r;
}

// A checked parameter: the cast is not null on the branch.
// rules: STN-112, STN-89
// expect: stone
int checked_then_cast(int* q) {
  if (q == nullptr) return 0;
  const int* r = static_cast<const int*>(q);
  return *r;
}

struct Shape {
  virtual ~Shape() = default;
  int sides = 0;
};
struct Square : Shape {
  int edge = 1;
};
// dynamic_cast may give null, whatever its operand.
// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
int dynamic_of_object(Shape& s) {
  Square* p = dynamic_cast<Square*>(&s);
  return p->edge;
}
