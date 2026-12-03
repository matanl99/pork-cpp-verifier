// SLV-75: ett ägande pekarfält (STN-106) översätts som std::unique_ptr,
// `{_Bool has; T v;}`: new T(...) = {1, värdet}, en nollpekare = {0},
// delete f = has 0, `if (f)`/`f == nullptr` läser has, och *f och f->m
// kräver has. Allokeringen antas lyckas (operator new betros).
// Klasser med egna flyttfunktioner (SLV-40) och T med egen destruktor
// översätts inte än.
// pork-args: --silver
#include <cassert>

class Box {
 public:
  // rules: SLV-75
  // expect: silver: assuming
  explicit Box(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver
  Box() {}
  // rules: SLV-75
  // expect: silver: assuming
  ~Box() { delete p_; }
  Box(Box&&) = delete;

  // rules: SLV-75
  // expect: silver
  int get() const { return p_ ? *p_ : 0; }
  // rules: SLV-75
  // expect: stone: not silver: owning field 'p_' is not null
  int unchecked() const { return *p_; }
  // rules: SLV-75
  // expect: silver
  bool empty() const { return p_ == nullptr; }
  // rules: SLV-75
  // expect: silver
  void set(int v) {
    if (p_ != nullptr) *p_ = v;
  }

 private:
  int* p_ = nullptr;
};

struct Node {
  int a;
  int b;
  // rules: SLV-75
  // expect: stone: not silver: arithmetic overflow on signed +
  int sum() const { return a + b; }
};

class Holder {
 public:
  // rules: SLV-75
  // expect: silver: assuming
  Holder(int a, int b) : n_(new Node{a, b}), z_(new int{}) {}
  // rules: SLV-75
  // expect: silver: assuming
  ~Holder() {
    delete n_;
    delete z_;
  }
  Holder(Holder&&) = delete;

  // rules: SLV-75
  // expect: silver
  int first() const { return n_ ? n_->a : -1; }
  // rules: SLV-75
  // expect: silver
  void reset() {
    if (n_) {
      n_->a = 0;
      n_->b = 0;
    }
  }
  // rules: SLV-75
  // expect: stone: not silver: arithmetic overflow on signed +
  int total() const { return n_ ? n_->a + n_->b : 0; }
  // rules: SLV-75
  // expect: silver
  int zero() const { return z_ ? *z_ : 1; }

 private:
  Node* n_;
  int* z_;
};

// rules: SLV-75
// expect: silver: assuming
int scoped(int v) {
  Box b{v};
  b.set(v);
  return b.get();
}

// rules: SLV-75
// expect: silver
int read(const Box& b) { return b.get(); }

// rules: SLV-75
// expect: silver: assuming
int holder_reset(int a) {
  Holder h{a, 2};
  h.reset();
  return h.first() + h.zero();
}

// Tillstånden efter konstruktorerna: tom, respektive med värdet.
// rules: SLV-75
// expect: silver: assuming
void fresh_states(int v) {
  Box a;
  Box b{v};
  assert(a.empty());
  assert(!b.empty() && b.get() == v);
}

// rules: SLV-75
// expect: stone: not silver: assertion 'a.get() == 1'
void wrong_state() {
  Box a;
  assert(a.get() == 1);
}

// --- Översätts inte än ------------------------------------------------------------

struct Noisy {
  int v;
  // rules: SLV-75
  // expect: silver
  ~Noisy() { v = 0; }
};

class OwnsNoisy {
 public:
  // rules: SLV-75
  // expect: stone: not silver: cannot translate to C: owning field 'p_' to Noisy, whose destruction runs a user-provided destructor
  OwnsNoisy() : p_(new Noisy{1}) {}
  // rules: SLV-75
  // expect: stone: not silver: cannot translate to C: owning field 'p_' to Noisy
  ~OwnsNoisy() { delete p_; }
  OwnsNoisy(OwnsNoisy&&) = delete;

 private:
  Noisy* p_;
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Box::unchecked", [] { Box b; return b.unchecked(); }},
    {"Node::sum", [] { Node n{2147483647, 1}; return n.sum() == 0 ? 0 : 1; }},
    {"Holder::total", [] { Holder h{2147483647, 1}; return h.total() == 0 ? 0 : 1; }},
    {"scoped", [] { return scoped(4) == 4 ? 0 : 1; }},
    {"read", [] { Box b{3}; return read(b) == 3 ? 0 : 1; }},
    {"fresh_states", [] { fresh_states(7); return 0; }},
    {"wrong_state", [] { wrong_state(); return 0; }},
    {"holder_reset", [] { return holder_reset(5) == 0 ? 0 : 1; }})
#endif
