// STN-196: std::indirect<T> (C++26) is a trusted value type and an owner in
// the loan model, like std::unique_ptr: *p and p-> borrow the owned object.
// It is valueless only after a move from it; every other constructor makes
// the object, so a default-constructed one may be dereferenced.
// std: c++26
// std-trust: builtin
#include <memory>
#include <utility>
#include <vector>

struct Point {
  int x;
  int y;
};

struct Shape {
  std::indirect<Point> corner;
  int sides = 4;
};

struct Slot {
  std::unique_ptr<int> value;
};

// rules: STN-196
// expect: stone: assuming
int read(const std::indirect<int>& p) { return *p; }

// rules: STN-196
// expect: stone: assuming
int column(const std::indirect<Point>& p) { return p->x + p->y; }

// rules: STN-196
// expect: stone: assuming
void store(std::indirect<int>& p, int v) { *p = v; }

// rules: STN-196
// expect: stone: assuming
std::indirect<int> made(int v) { return std::indirect<int>(v); }

// A copy owns an object of its own.
// rules: STN-196
// expect: stone: assuming
int deep_copy(const std::indirect<int>& p) {
  std::indirect<int> q = p;
  *q += 1;
  return *p + *q;
}

// rules: STN-196
// expect: stone: assuming
int defaulted() {
  std::indirect<int> p;
  return *p;
}

// rules: STN-196
// expect: stone: assuming
int in_place() {
  std::indirect<Point> p(std::in_place, 1, 2);
  return p->y;
}

// rules: STN-196
// expect: stone: assuming
int field_defaulted() {
  Shape s;
  return s.corner->x + s.sides;
}

// rules: STN-196
// expect: stone: assuming
int moved_to(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  return *q;
}

// rules: STN-196, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
int moved_from(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  return *p + *q;
}

// rules: STN-196, STN-89
// expect: stone: assuming
int checked(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  // analyzer: cplusplus.Move: valueless_after_move() is the query for a moved-from indirect ([indirect.obs])
  if (p.valueless_after_move()) return *q;
  return *p;
}

// Assigned again after the move: it owns an object.
// rules: STN-196, STN-89
// expect: stone: assuming
int assigned_again(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  p = std::indirect<int>(5);
  return *p + *q;
}

// A copy of a valueless one is valueless.
// rules: STN-196, STN-89
// expect: not-stone: loans: dereferences 'r', which may be empty
int copied_valueless(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  std::indirect<int> r(2);
  r = p;
  return *r + *q;
}

// rules: STN-196, STN-89
// expect: not-stone: loans: dereferences 'r', which may be empty
int swapped_valueless(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  std::indirect<int> r(2);
  r.swap(p);
  return *r + *q;
}

// rules: STN-196, STN-89
// expect: stone: assuming
void take(std::indirect<int>& p) { std::indirect<int> q = std::move(p); }

// rules: STN-196, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
int after_take() {
  std::indirect<int> p(1);
  take(p);
  return *p;
}

// rules: STN-196, STN-62
// expect: not-stone: loans: changes 'p' while 'r' borrows 'p[*]' and is used later
int loan_then_assign() {
  std::indirect<int> p(3);
  int& r = *p;
  p = std::indirect<int>(4);
  return r;
}

// rules: STN-196, STN-62
// expect: not-stone: loans: changes 'p' while 'r' borrows 'p[*]' and is used later
int loan_then_move() {
  std::indirect<int> p(3);
  int& r = *p;
  std::indirect<int> q = std::move(p);
  return r + *q;
}

// Copying reads p only: the loan of *p stays valid.
// rules: STN-196, STN-62
// expect: stone: assuming
int loan_then_copy(std::indirect<int>& p) {
  int& r = *p;
  std::indirect<int> q = p;
  return r + *q;
}

// rules: STN-196, STN-62
// expect: not-stone: loans: changes 'p[*]' while 'r' borrows 'p[*][*]' and is used later
int loan_into_vector() {
  std::indirect<std::vector<int>> p(std::vector<int>{1, 2});
  int& r = (*p)[0];
  p->push_back(3);
  return r;
}

// rules: STN-196
// expect: stone: assuming
int both(std::indirect<int>& a, std::indirect<int>& b) {
  *a = 1;
  *b = 2;
  return *a;
}

// rules: STN-196
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'both' may be the same object
int both_same(std::indirect<int>& a) { return both(a, a); }

// rules: STN-196
// expect: stone: assuming
bool same(const std::indirect<int>& a, const std::indirect<int>& b) { return a == b; }

// rules: STN-196
// expect: stone: assuming
int in_vector() {
  std::vector<std::indirect<int>> v;
  v.emplace_back(3);
  return *v[0];
}

// An element constructed without arguments owns a value-initialised object.
// rules: STN-196, STN-89
// expect: stone: assuming
int in_vector_defaulted() {
  std::vector<std::indirect<int>> v;
  v.emplace_back();
  return *v[0];
}

// A copy of one that may be valueless may be valueless.
// rules: STN-196, STN-89
// expect: not-stone: loans: dereferences 'v[*]', which may be empty
int in_vector_valueless(std::indirect<int> p) {
  std::indirect<int> q = std::move(p);
  std::vector<std::indirect<int>> v;
  v.emplace_back(p);
  return *v[0] + *q;
}

// The owned object's own owners are followed: Slot() leaves value empty.
// rules: STN-196, STN-89
// expect: not-stone: loans: dereferences 'h[*].value', which may be empty
int owned_owner() {
  std::indirect<Slot> h;
  return *h->value;
}
