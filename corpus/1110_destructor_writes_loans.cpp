// STN-172: a destructor that runs program code is a call where its object
// dies: what the object borrows exclusively, and can write through, may be
// null afterwards. A local, an element of an array or a container, a
// temporary at the end of its full-expression, and a temporary whose life
// a reference extends.

// std-trust: builtin
#include <array>
#include <vector>

struct V {
  int n;
};
struct Ref {
  const V* p;
  int k;
};
struct Chain {
  const Ref* r;
};

struct W {
  Chain& c;
  // rules: STN-172
  // expect: stone
  ~W() { c.r = nullptr; }
};

struct X {
  Ref& x;
  // rules: STN-172
  // expect: stone
  ~X() { x.p = nullptr; }
  // rules: STN-172
  // expect: stone
  int get() const { return 1; }
};

struct Outer {
  X inner;
};

struct G {
  Chain& c;
  std::array<int, 2> a{1, 2};
  // rules: STN-172
  // expect: stone: assuming type std::array
  ~G() { c.r = nullptr; }
  // rules: STN-172
  // expect: stone: assuming type std::array
  int one() const { return 1; }
  // rules: STN-172
  // expect: stone: assuming type std::array
  const std::array<int, 2>& arr() const { return a; }
};

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int chain_local(Chain& c) {
  if (c.r != nullptr) {
    { W w{c}; }
    return c.r->k;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int field_local(Ref& x) {
  if (x.p != nullptr) {
    { X w{x}; }
    return x.p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int member_destructor(Ref& x) {
  if (x.p != nullptr) {
    { Outer o{{x}}; }
    return x.p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int array_element(Ref& x) {
  if (x.p != nullptr) {
    { X a[1] = {{x}}; }
    return x.p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int container_element(Ref& x) {
  if (x.p != nullptr) {
    {
      std::vector<X> v;
      v.push_back(X{x});
    }
    return x.p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int temporary(Ref& x) {
  if (x.p != nullptr) {
    X{x};
    return x.p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int temporary_in_expression(Ref& x) {
  if (x.p != nullptr) {
    int g = X{x}.get();
    return x.p->n + g;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int extended_temporary(Ref& x) {
  if (x.p != nullptr) {
    { const X& w = X{x}; }
    return x.p->n;
  }
  return 0;
}

// A temporary in a comma expression of a declaration's initializer.
// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int in_initializer(Chain& c) {
  if (c.r != nullptr) {
    int z = (W{c}, 0);
    return c.r->k + z;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int in_condition(Chain& c) {
  if (c.r != nullptr) {
    if ((W{c}, true)) return c.r->k;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int in_while(Chain& c) {
  if (c.r != nullptr) {
    while ((W{c}, true)) return c.r->k;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int in_switch(Chain& c) {
  if (c.r != nullptr) {
    switch (G{c}.one()) {
      case 1:
        return c.r->k;
      default:
        break;
    }
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int in_for_condition(Chain& c) {
  if (c.r != nullptr) {
    for (int i = 0; i < G{c}.one(); ++i) return c.r->k;
  }
  return 0;
}

// The range's temporary lives until the end of the loop (C++23).
// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_range(Chain& c) {
  if (c.r != nullptr) {
    int s = 0;
    for (int x : G{c}.arr()) s += x;
    return c.r->k + s;
  }
  return 0;
}

// --- unchanged: nothing to write through, or tested after ---------------------

struct Reader {
  const Ref& x;
  // rules: STN-172
  // expect: stone
  int k() const { return x.k; }
  // rules: STN-172
  // expect: stone
  ~Reader() {}
};

// rules: STN-172
// expect: stone
int const_member(Ref& x) {
  if (x.p != nullptr) {
    { Reader q{x}; }
    return x.p->n;
  }
  return 0;
}

// rules: STN-172
// expect: stone: assuming type std::array
int inside_range(Chain& c) {
  if (c.r != nullptr) {
    int s = 0;
    for (int x : G{c}.arr()) s += x + c.r->k;
    return s;
  }
  return 0;
}

// The temporary dies after the read, at the end of the full-expression.
// rules: STN-172
// expect: stone: assuming type std::array
int read_before_end(Chain& c) {
  if (c.r != nullptr) return G{c}.one() + c.r->k;
  return 0;
}

// rules: STN-172
// expect: stone
int tested_after(Ref& x) {
  { X w{x}; }
  if (x.p != nullptr) return x.p->n;
  return 0;
}
