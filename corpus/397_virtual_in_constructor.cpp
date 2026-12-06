// STN-115 (P-59): ett virtuellt anrop på *this direkt i en konstruktors eller
// destruktors kropp når klassens egen slutliga override ([class.cdtor]/4). Det
// är ett direkt anrop, inte dispatch, och ger en varning (C++ Core Guidelines
// C.82). I initieringslistan, i en lambda, genom en hjälpmetod och på ett
// annat objekt är anropet fortfarande dispatch.

namespace v {

int g_state = 0;

class Base {
 public:
  // rules: STN-115, STN-52
  // expect: stone
  Base() {
    // expect-warning: calls virtual 'init' in a constructor; overrides in derived classes are not called (C.82)
    init();
    // expect-warning: calls virtual 'init' in a constructor; overrides in derived classes are not called (C.82)
    this->init();
    // expect-warning: calls virtual 'init' in a constructor; overrides in derived classes are not called (C.82)
    (*this).init();
  }
  // rules: STN-115, STN-52
  // expect: stone
  virtual ~Base() {
    // expect-warning: calls virtual 'fini' in a destructor; overrides in derived classes are not called (C.82)
    fini();
  }
  // rules: STN-52
  // expect: stone
  virtual void init() { n_ += 1; }
  // rules: STN-52
  // expect: stone
  virtual void fini() { n_ = 0; }
  // rules: STN-52
  // expect: stone
  int value() const { return n_; }

  // Genom en hjälpmetod: dispatch, som förut.
  // rules: STN-115, STN-52
  // expect: not-stone: dispatches to non-stone 'v::Bad::init'
  void helper() { init(); }

 protected:
  int n_ = 0;
};

class Bad : public Base {
 public:
  // rules: STN-52
  // expect: not-stone: uses variable 'v::g_state' with static storage
  void init() override { g_state = 1; }
};

// Initieringslistan och en lambda: dispatch, som förut.
class InList : public Base {
 public:
  // Initieringslistan (som inte får använda *this alls) och en lambda.
  // rules: STN-115, STN-52
  // expect: not-stone: initializer of 'k_' uses *this
  InList() : k_((init(), 2)) {}
  // rules: STN-115, STN-52
  // expect: not-stone
  explicit InList(int) {
    auto f = [this] { init(); };
    f();
  }

 private:
  int k_ = 0;
};

// Ett annat objekt av samma klass: dispatch.
class Copying : public Base {
 public:
  // rules: STN-115, STN-52
  // expect: not-stone: dispatches to non-stone 'v::Bad::init'
  explicit Copying(Base& other) { other.init(); }
};

// En härledd klass som inte överskuggar: Base::init är den slutliga
// overriden i Derived, och det är den som körs.
class Derived : public Base {
 public:
  // rules: STN-115, STN-52
  // expect: stone
  Derived() {
    // expect-warning: calls virtual 'init' in a constructor; overrides in derived classes are not called (C.82)
    init();
  }
};

// En final klass: ingen varning, inga härledda klasser finns.
class Last final : public Base {
 public:
  // rules: STN-115, STN-52
  // expect: stone
  Last() { init(); }
  // rules: STN-52
  // expect: stone
  void init() override { n_ = 3; }
};

// Rent virtuellt: odefinierat i konstruktorn, underkänt som förut.
class Abstract {
 public:
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'v::Abstract::make' on the object under construction or destruction
  Abstract() { make(); }
  // rules: STN-52
  // expect: stone
  virtual ~Abstract() = default;
  virtual void make() = 0;
};

// En klassmall: samma regel per instans.
template <class T>
class Holder {
 public:
  // rules: STN-115, STN-52
  // expect: stone
  Holder() {
    // expect-warning: calls virtual 'set' in a constructor; overrides in derived classes are not called (C.82)
    set();
  }
  // rules: STN-52
  // expect: stone
  virtual ~Holder() = default;
  // rules: STN-52
  // expect: stone
  virtual void set() { t_ = T{}; }
  // rules: STN-52
  // expect: stone
  T get() const { return t_; }

 private:
  T t_{};
};

template class Holder<int>;

}  // namespace v

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"v::Base::Base", [] { v::Base b; return b.value() == 3 ? 0 : 1; }},
    {"v::Derived::Derived", [] { v::Derived d; return d.value() == 4 ? 0 : 1; }},
    {"v::Last::Last", [] { v::Last l; return l.value() == 3 ? 0 : 1; }},
    {"v::Holder<int>::Holder", [] { v::Holder<int> h; return h.get(); }},
    // Bad:s init körs aldrig under Base:s konstruktor.
    {"v::Base::Base", [] { v::Bad b; return (v::g_state == 0 && b.value() == 3) ? 0 : 1; }})
#endif
