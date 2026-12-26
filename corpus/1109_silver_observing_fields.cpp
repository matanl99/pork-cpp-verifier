// pork-args: --silver
//
// SLV-201: an observing pointer field `const T *` (STN-172) is a pointer
// in C. An input's field is null or the address of an object of its own
// with any valid value, so a read through it is checked. It is given
// null, `&x`, another such field or a pointer parameter; a constructor
// that stores the address of a `const T&` parameter takes it as a pointer
// in C, so the address is the caller's object. Two such pointers compared
// are not translated: the model's objects are separate, the caller's may
// be one.

// std-trust: builtin
#include <variant>

struct V {
  int n;
};
struct Ref {
  const V* p = nullptr;
  int k = 1;
};

// rules: SLV-201
// expect: stone: not silver (error): division by zero in r.p->n / r.k
// expect[esbmc]: stone: not silver (error): arithmetic overflow on signed /
int divided(const Ref& r) { return r.p != nullptr ? r.p->n / r.k : 0; }

// rules: SLV-201
// expect: silver
// expect[esbmc]: stone: not silver (error): dereference failure: pointer NULL
int guarded(const Ref& r) { return r.p != nullptr && r.p->n != 0 ? 100 / r.p->n : 0; }

// rules: SLV-201
// expect: stone: not silver (error): division by zero in 100 / r.p->n
// expect[esbmc]: stone: not silver (error): dereference failure: pointer NULL
int unguarded(const Ref& r) { return r.p != nullptr ? 100 / r.p->n : 0; }

// rules: SLV-201
// expect: silver
int star(const Ref& r) { return !r.p ? 0 : (*r.p).n % 7; }

// rules: SLV-201
// expect: silver
int local(int a) {
  V v{a};
  Ref r{&v, 2};
  return divided(r);
}

// rules: SLV-201
// expect: silver
int reassigned(int a, int b) {
  V v{a};
  V w{b};
  Ref r{&v, 1};
  r.p = &w;
  return r.p->n;
}

// rules: SLV-201
// expect: silver
int from_field(const Ref& q) {
  Ref r;
  r.p = q.p;
  return r.p != nullptr ? r.p->n % 3 : 0;
}

// rules: SLV-201
// expect: silver
int from_parameter(const V* w) {
  Ref r;
  r.p = w;
  return r.p != nullptr ? r.p->n % 3 : 0;
}

class Holder {
 public:
  // rules: SLV-201
  // expect: silver
  explicit Holder(const V& v) : p_(&v) {}

  // rules: SLV-201
  // expect: silver
  int get() const { return p_ != nullptr ? p_->n % 5 : 0; }

 private:
  const V* p_;
};

// rules: SLV-201
// expect: silver
int held(int a) {
  V v{a};
  Holder h(v);
  return h.get();
}

// rules: SLV-201
// expect: stone: not silver (not supported): cannot translate to C: comparison of the pointer member 'p' with another pointer (not translated: the model's objects are separate)
bool same(const Ref& r, const Ref& q) { return r.p == q.p; }

// rules: SLV-201
// expect: stone: not silver (not supported): cannot translate to C: the value of the pointer member 'p' (not translated: only null, &x, a pointer member or a pointer parameter)
int from_get_if(const std::variant<int, V>& x) {
  Ref r;
  r.p = std::get_if<V>(&x);
  return r.p != nullptr ? r.p->n % 3 : 0;
}
