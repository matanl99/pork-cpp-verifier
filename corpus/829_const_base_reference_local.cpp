// A local const reference to a polymorphic class, bound to a variable of
// the function (a local or a parameter, maybe converted to the base), as a
// parameter `const Base&` is (STN-50): the variable is in scope where the
// reference is declared, so it outlives it, and a call through it
// dispatches. Bound to anything else it stays rejected, and the rules that
// keep any reference from outliving its object (captures, tasks, returns)
// hold for it.

#include <functional>
#include <future>

namespace local_alias {

struct Base {
  // rules: STN-50
  // expect: stone
  virtual int get() const { return 1; }
  // rules: STN-50
  // expect: stone
  virtual ~Base() = default;
};

struct D final : Base {
  // rules: STN-50
  // expect: stone
  int get() const override { return 2; }
};

// rules: STN-50
// expect: stone
D make() { return D{}; }

// rules: STN-50
// expect: stone: assuming dispatch local_alias::Base::get
int to_local() {
  D d;
  const Base& b = d;
  return b.get();
}

// rules: STN-50
// expect: stone: assuming dispatch local_alias::Base::get
int to_parameter(const D& d) {
  const Base& b = d;
  return b.get();
}

// rules: STN-50
// expect: not-stone: local variable 'b' has type const Base & (local_alias::Base is polymorphic)
int to_temporary() {
  const Base& b = make();
  return b.get();
}

// rules: STN-50
// expect: not-stone: local variable 'b' has type Base & (local_alias::Base is polymorphic)
int not_const(D& d) {
  Base& b = d;
  return b.get();
}

struct Holder {
  D d;
  // rules: STN-50
  // expect: not-stone: local variable 'b' has type const Base & (local_alias::Base is polymorphic)
  int to_field() const {
    const Base& b = d;
    return b.get();
  }
};

// The variable may change while the reference lives: the reference still
// names the same live object (as for `const V& r = v;` of a value type).
// rules: STN-50
// expect: stone: assuming dispatch local_alias::Base::get
int changed_while_aliased() {
  D d;
  const Base& b = d;
  int before = b.get();
  d = D{};
  return before + b.get();
}

// No way for the reference to outlive the variable: a lambda may not
// capture it, a task may not borrow it, and it may not be returned.
// rules: STN-50
// expect: not-stone: lambda captures 'b' of type const Base & (local_alias::Base is polymorphic)
int captured() {
  D d;
  const Base& b = d;
  auto f = [&b] { return b.get(); };
  return f();
}

// rules: STN-50
// expect: stone: assuming dispatch local_alias::Base::get
int task(const Base& x) { return x.get(); }

// rules: STN-50, STN-192, STN-250
// expect: not-stone: calls std::async with the argument std::cref(b), which lends the task a local_alias::Base, which may not be shared: it is not a value type
int lent_to_task() {
  D d;
  const Base& b = d;
  auto t = std::async(std::launch::async, task, std::cref(b));
  return t.get();
}

// rules: STN-50
// expect: not-stone: return type const Base & (local_alias::Base is polymorphic)
const Base& returned(const D& d) {
  const Base& b = d;
  return b;
}

}  // namespace local_alias
