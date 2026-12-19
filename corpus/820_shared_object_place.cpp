// STN-236: the object behind every std::shared_ptr<T> of one T is one place
// for the loan model. A write through one owner ends the loans into the
// object through every other owner, also through a call, so writes through
// shared ownership are allowed (STN-88) where no such loan is alive.
// std-trust: builtin

#include <future>
#include <memory>
#include <vector>

#include <pork/annotations.hpp>

struct Data {
  std::vector<int> v;
  int n = 0;
};

struct Holder {
  std::shared_ptr<Data> kept;
};

struct Node {
  std::unique_ptr<int> part;
};

// rules: STN-236
// expect: stone: assuming
void keep(Holder& h, std::shared_ptr<Data> p) { h.kept = p; }

// rules: STN-236, STN-88
// expect: stone: assuming
int bump(std::shared_ptr<Data> p, const int& d) {
  p->v.clear();
  p->v.shrink_to_fit();
  return d;
}

// rules: STN-236, STN-88
// expect: stone: assuming
void clear_kept(Holder& h) {
  if (h.kept) {
    h.kept->v.clear();
    h.kept->v.shrink_to_fit();
  }
}

// rules: STN-236
// expect: stone: assuming
void set_n(Data& d) { d.n = 3; }

// A value copied out first, then the object changed through another owner.
// rules: STN-236
// expect: stone: assuming
int copied_first() {
  auto sp = std::make_shared<Data>();
  sp->v = {1, 2, 3};
  int first = sp->v[0];
  Holder h;
  keep(h, sp);
  clear_kept(h);
  return first;
}

// rules: STN-236, STN-88
// expect: stone: assuming
int write_no_loan() {
  auto sp = std::make_shared<Data>();
  sp->n = 2;
  set_n(*sp);
  sp->v.push_back(1);
  return sp->n;
}

// Different element types are different objects.
// rules: STN-236
// expect: stone: assuming
int other_type(std::shared_ptr<std::vector<int>> a, std::shared_ptr<Data> b) {
  const int& r = (*a)[0];
  b->v.clear();
  return r;
}

// A scalar changed through another owner: the reference stays valid.
// rules: STN-236
// expect: stone: assuming
int scalar_changed(std::shared_ptr<Data> a, std::shared_ptr<Data> b) {
  const int& r = a->n;
  b->n = 4;
  return r;
}

// An argument into the object, and a call that changes the object through
// its own owner.
// rules: STN-236, STN-62
// expect: not-stone: loans: operand 'sp[*].v[*]' of the call to 'bump' may be changed by the call through another owner
int same_call() {
  auto sp = std::make_shared<Data>();
  sp->v = {1, 2, 3};
  return bump(sp, sp->v[0]);
}

// The callee keeps a copy; a later call clears through it.
// rules: STN-236
// expect: not-stone: loans: changes 'h.kept[*].v' while 'first' borrows 'sp[*].v[*]'
int kept_then_cleared() {
  auto sp = std::make_shared<Data>();
  sp->v = {1, 2, 3};
  const int& first = sp->v[0];
  Holder h;
  keep(h, sp);
  clear_kept(h);
  return first;
}

// rules: STN-236
// expect: not-stone: loans: changes 'b[*].v' while 'first' borrows 'a[*].v[*]'
int two_copies() {
  auto a = std::make_shared<Data>();
  a->v = {1, 2, 3};
  std::shared_ptr<Data> b = a;
  const int& first = a->v[0];
  b->v.clear();
  b->v.shrink_to_fit();
  return first;
}

// An owner in a container.
// rules: STN-236
// expect: not-stone: loans: changes 'b[*].v' while 'r' borrows 'all[*].v[*][*]'
int in_vector(std::vector<std::shared_ptr<Data>>& all, std::shared_ptr<Data> b) {
  const int& r = all[0]->v[0];
  b->v.clear();
  return r;
}

// rules: STN-236
// expect: not-stone: loans: changes 'q[*].v' while the range-for iterator borrows 'p[*].v[*]'
int push_while_iterating(std::shared_ptr<Data> p, std::shared_ptr<Data> q) {
  int s = 0;
  for (int x : p->v) {
    q->v.push_back(x);
    s += x;
  }
  return s;
}

// The owner itself goes while a reference through it lives.
// rules: STN-236, STN-88
// expect: not-stone: loans: changes 'a' while 'r' borrows 'a[*].n'
int reset_while_ref() {
  auto a = std::make_shared<Data>();
  const int& r = a->n;
  a.reset();
  return r;
}

// An owner inside the object: its emptiness is followed per path.
// rules: STN-236, STN-88, STN-89
// expect: not-stone: writes through shared ownership (std::shared_ptr<Node>: Node holds an owner whose emptiness other owners would not see
void empty_part(std::shared_ptr<Node> p) { p->part.reset(); }

// rules: STN-236
// expect: stone: assuming
void touch(std::shared_ptr<Data> q) { q->n = 2; }

// A lambda that changes the object through a call.
// rules: STN-236
// expect: not-stone: loans: lambda at line 170: changes '(the object behind a std::shared_ptr<Data>).n' in a lambda
int in_lambda(std::shared_ptr<Data> p) {
  auto f = [](std::shared_ptr<Data> q) { touch(q); };
  f(p);
  return p->n;
}

// rules: STN-236, STN-190
// expect: stone: assuming
int read_task(std::shared_ptr<const Data> p) { return p->n; }

// A task gets the object as a loan until it is waited for (STN-237).
// rules: STN-236, STN-237, STN-190
// expect: stone: assuming
int to_task(std::shared_ptr<Data> p) {
  auto f = std::async(read_task, p);
  return f.get();
}

// Data is written through shared ownership above, so no queue port may
// carry an owner of it: its other side is never waited for.
class PORK_QUEUE Outbox {
 public:
  virtual ~Outbox() = default;
  virtual void post(std::shared_ptr<const Data> d) = 0;
};

// rules: STN-236, STN-207
// expect: not-stone: hands a std::shared_ptr of Data to another thread while
void to_queue(Outbox& out, std::shared_ptr<const Data> d) { out.post(d); }
