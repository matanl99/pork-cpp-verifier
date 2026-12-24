// STN-186: a std::unique_ptr<T> that a Stone function receives may own an
// object made by code that is not Stone. When that code fills a
// std::unique_ptr<T> from outside the owner model (a raw pointer, a
// new-expression of another form, a std::unique_ptr<D> whose D is not a
// polymorphic value), every Stone function that can receive a
// std::unique_ptr<T> from outside (a parameter, a field of its class) is
// rejected, and the reason names where the object came from. Each case has its
// own type, since the rule holds per element type over the whole program.
// std-trust: builtin
#include <iostream>
#include <memory>

// ---- Rejected: a raw pointer from code that is not Stone ------------------
namespace raw {
static int global = 3;
// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer
std::unique_ptr<int> make() { return std::unique_ptr<int>(&global); }
// rules: STN-186
// expect: not-stone: Owner origins are tracked across the whole program by element type, including owners in fields
bool present(const std::unique_ptr<int>& p) { return p != nullptr; }
// rules: STN-186
// expect: not-stone: may own an object from 'raw::make'
int read(const std::unique_ptr<int>& p) { return p ? *p : 0; }
}  // namespace raw

// ---- Rejected: reset with a raw pointer ------------------------------------
namespace reset {
struct R {
  int v = 0;
};
static R global;
// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer
void refill(std::unique_ptr<R>& p) { p.reset(&global); }
// rules: STN-186
// expect: not-stone: may own an object from 'reset::refill'
void drop(std::unique_ptr<R>& p) { p.reset(); }
}  // namespace reset

// ---- Rejected: an array new in a single-object owner -----------------------
namespace array {
struct A {
  // rules: STN-50
  // expect: stone
  virtual ~A() = default;
  int v = 1;
};
// rules: STN-69
// expect: not-stone
std::unique_ptr<A> make() { return std::unique_ptr<A>(new A[2]); }
// rules: STN-186
// expect: not-stone: makes it own a new array::A[]
int take(std::unique_ptr<A> p) { return p ? p->v : 0; }
}  // namespace array

// ---- Rejected: a class that is not a polymorphic value, converted ----------
namespace linked {
struct B {
  // rules: STN-50
  // expect: stone
  virtual ~B() = default;
  // rules: STN-50
  // expect: stone
  virtual int f() const { return 1; }
};
struct Linked : B {
  // rules: STN-50
  // expect: stone
  explicit Linked(const int& r) : r_(r) {}
  const int& r_;
  // rules: STN-50
  // expect: stone
  int f() const override { return r_; }
};
// rules: STN-69
// expect: not-stone
std::unique_ptr<B> make() {
  int x = 7;
  std::unique_ptr<Linked> p = std::make_unique<Linked>(x);
  return p;
}
// rules: STN-186
// expect: not-stone: converts a std::unique_ptr<linked::Linked>, not a polymorphic value
int call(const std::unique_ptr<B>& p) { return p ? p->f() : 0; }
}  // namespace linked

// ---- Rejected: a field of the class -----------------------------------------
namespace field {
struct F {
  int v = 2;
};
static F global;
struct Holder {
  std::unique_ptr<F> p;
  // rules: STN-186
  // expect: not-stone: may own an object from 'field::adopt'
  int value() const { return p ? p->v : 0; }
};
// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer
void adopt(Holder& h) { h.p = std::unique_ptr<F>(&global); }
}  // namespace field

// ---- Rejected: carried over a conversion -----------------------------------
namespace carried {
struct B {
  // rules: STN-50
  // expect: stone
  virtual ~B() = default;
  // rules: STN-50
  // expect: stone
  virtual int f() const { return 1; }
};
struct D final : B {
  int v = 2;
  // rules: STN-50
  // expect: stone
  int f() const override { return v; }
};
static D global;
// rules: STN-69
// expect: not-stone: takes ownership of a raw pointer
std::unique_ptr<D> make() { return std::unique_ptr<D>(&global); }
// rules: STN-69
// expect: not-stone
std::unique_ptr<B> widen() { return std::unique_ptr<B>(make()); }
// rules: STN-186
// expect: not-stone: may own an object from 'carried::make'
int call(const std::unique_ptr<B>& p) { return p ? p->f() : 0; }
}  // namespace carried

// ---- Allowed: objects that std::make_unique or new made --------------------
namespace ok {
struct B {
  // rules: STN-50
  // expect: stone
  virtual ~B() = default;
  // rules: STN-50
  // expect: stone
  virtual int f() const { return 1; }
};
struct D final : B {
  int v = 2;
  // rules: STN-50
  // expect: stone
  int f() const override { return v; }
};
struct E {
  int v = 4;
};
// rules: STN-186
// expect: stone: assuming
int call(const std::unique_ptr<B>& p) { return p ? p->f() : 0; }
// rules: STN-186
// expect: stone: assuming
int read(const std::unique_ptr<E>& p) { return p ? p->v : 0; }
// rules: STN-186
// expect: stone: assuming
int count(const std::unique_ptr<long>& p) { return p ? static_cast<int>(*p) : 0; }
// Not Stone for other reasons (output), but its owners are made right.
// rules: STN-186
// expect: not-stone
int show() {
  std::unique_ptr<B> b = std::make_unique<D>();
  std::unique_ptr<B> c(new D);
  std::unique_ptr<E> e(new E);
  std::unique_ptr<E> moved(e.release());
  std::unique_ptr<long> i = std::make_unique<long>(5);
  std::cout << call(b) + call(c) + read(moved) + count(i) << '\n';
  return 0;
}
}  // namespace ok

// rules: STN-186
// expect: main: not-stone
int main() {
  int r = raw::read(raw::make());
  std::unique_ptr<reset::R> rp;
  reset::refill(rp);
  (void)rp.release();
  (void)array::take(nullptr);
  (void)linked::call(nullptr);
  field::Holder h;
  field::adopt(h);
  (void)h.p.release();
  return r + ok::show();
}
