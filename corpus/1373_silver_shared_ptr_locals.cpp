// pork-args: --silver
//
// SLV-118: a local std::shared_ptr is a C pointer to an object that
// std::make_shared puts on the heap, and copies share it, so a write
// through one owner is seen through all. A std::weak_ptr is the same
// pointer; lock() gives it, and expired() is false, while a local
// std::shared_ptr in scope still holds the object. A shared owner as a
// parameter, a field outside an SLV-118 placeholder, or inside another
// std type is not in the model.

// std-trust: builtin
#include <memory>
#include <utility>
#include <vector>

struct Pair {
  int a;
  int b;
};

// rules: SLV-118
// expect: silver: assuming
int copied(int x) {
  auto p = std::make_shared<int>(x % 7);
  auto q = p;
  return *q;
}

// rules: SLV-118
// expect: silver: assuming
int members(int x) {
  auto p = std::make_shared<Pair>(Pair{x % 10, 2});
  auto q = p;
  q->b = 3;
  return p->a + p->b;
}

// Two owners, one object: the write through q is the value p reads.
// rules: SLV-118
// expect: stone: not silver (error): division by zero
int through_other_owner(int x) {
  auto p = std::make_shared<int>(x % 5 + 1);
  auto q = p;
  *q = 0;
  return 10 / *p;
}

// rules: SLV-118
// expect: silver: assuming
int empty_until_made(bool made) {
  std::shared_ptr<int> p;
  if (made) p = std::make_shared<int>(1);
  return p ? *p : 0;
}

// A move takes the object; reset() empties the owner.
// rules: SLV-118
// expect: silver: assuming
int moved_and_reset(int x) {
  auto p = std::make_shared<int>(x % 5);
  auto q = std::move(p);
  int r = *q;
  p = std::make_shared<int>(2);
  r += (p == q ? 100 : *p);
  q.reset();
  return r + (q ? 100 : 0);
}

// == compares the objects; swap exchanges them.
// rules: SLV-118
// expect: silver: assuming
int same_object() {
  auto p = std::make_shared<int>(3);
  auto q = std::make_shared<int>(3);
  auto c = p;
  int r = (p == q ? 100 : 0) + (c == p ? 1 : 100);
  p.swap(q);
  return r + (c == q ? 1 : 100);
}

// rules: SLV-118
// expect: silver: assuming
int locked_while_owned() {
  auto p = std::make_shared<int>(4);
  std::weak_ptr<int> w = p;
  auto s = w.lock();
  return 10 / (s ? *s : 0);
}

// After the last owner went, lock() is empty, so the divisor is 1.
// rules: SLV-118
// expect: silver: assuming
int locked_after_reset() {
  auto p = std::make_shared<int>(1);
  std::weak_ptr<int> w = p;
  p.reset();
  auto s = w.lock();
  return 10 / (s ? 0 : 1);
}

// Another copy keeps the object: lock() gives it, so the divisor is 5.
// rules: SLV-118
// expect: silver: assuming
int kept_by_a_copy() {
  auto p = std::make_shared<int>(5);
  auto keep = p;
  std::weak_ptr<int> w = p;
  p.reset();
  auto s = w.lock();
  return 10 / (s ? *s : 0);
}

// The owner's block has ended: expired, so the divisor is 1.
// rules: SLV-118
// expect: silver: assuming
int owner_out_of_scope() {
  std::weak_ptr<int> w;
  {
    auto p = std::make_shared<int>(6);
    w = p;
  }
  return 10 / (w.expired() ? 1 : 0);
}

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: parameter of type holding a std::shared_ptr (not translated yet)
int from_parameter(const std::shared_ptr<int>& p) { return p ? *p % 3 : 0; }

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: local variable 'v' of type holding a std::shared_ptr (not translated yet)
int in_a_vector() {
  std::vector<std::shared_ptr<int>> v;
  v.push_back(std::make_shared<int>(1));
  return *v[0];
}
