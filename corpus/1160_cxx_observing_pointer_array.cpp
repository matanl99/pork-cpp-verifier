// STN-260 in C++: a field `const T *p[N]` of a C++ aggregate that is a
// struct of C (STN-17) is a fixed array of observing pointers, one weak
// place p[*], as in C. A read through an element of a parameter's struct,
// or of *this in a method, is a requirement on the caller, which meets it
// only with a p[*] known non-null or from its own entry. A lambda's copy
// does not carry the states. A class with a user-provided constructor is
// no struct of C.
#include <vector>

struct Item {
  int n;
};

struct Pair {
  const Item* p[2];
  int k;
};

struct Holder {
  const Item* p[2];
  // rules: STN-260
  // expect: stone: requires non-empty 'this->p[*]'
  int get() const { return p[0]->n; }
};

struct Built {
  const Item* p[2];
  // rules: STN-260, STN-172
  // expect: not-stone: member of non-object type Built (field 'p' of Built has type const Item *[2] (element type const Item *))
  Built() : p{nullptr, nullptr} {}
};

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int first(Pair r) { return r.p[0]->n; }

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int first_ref(const Pair& r) { return r.p[0]->n; }

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int passes_on(Pair r) { return first(r); }

// rules: STN-260
// expect: stone: requires non-empty 'h.p[*]'
int Holder_get(const Holder& h) { return h.p[1]->n; }

// rules: STN-260
// expect: stone
int both_given(int a) {
  Item i{a};
  Item j{a + 1};
  Pair r{{&i, &j}, 2};
  return r.p[0]->n + first(r) + first_ref(r) + first(Pair{{&j, &i}, 1});
}

// rules: STN-260
// expect: stone
int method_given(int a) {
  Item i{a};
  Holder h{{&i, &i}};
  return h.get();
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first', which assumes it is not
int null_to_caller(int a) {
  Item i{a};
  Pair r{{&i, nullptr}, 1};
  return first(r);
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first', which assumes it is not
int null_in_place(int a) {
  Item i{a};
  return first(Pair{{&i, nullptr}, 1});
}

// rules: STN-260
// expect: not-stone: passes 'h.p[*]', which may be empty, to 'Holder::get', which assumes it is not
int method_null(int a) {
  Item i{a};
  Holder h{{&i, nullptr}};
  return h.get();
}

// A temporary as the object of a call has no states.
// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'Holder::get', which assumes it is not
int method_on_temporary(int a) {
  Item i{a};
  return Holder{{&i, &i}}.get();
}

// The elements of a container of structs are not followed.
// rules: STN-260
// expect: not-stone: passes 'v[*].p[*]', which may be empty, to 'first_ref', which assumes it is not
int container_element(int a) {
  Item i{a};
  std::vector<Pair> v;
  v.push_back(Pair{{nullptr, &i}, 1});
  return first_ref(v[0]);
}

// rules: STN-260
// expect: not-stone: lambda at line 112: dereferences a pointer, which may be null
int lambda_copy(int a) {
  Item i{a};
  Pair r{{&i, &i}, 1};
  auto f = [r] { return r.p[1]->n; };
  return f();
}

// rules: STN-260
// expect: not-stone: returns a loan of 'i', which does not outlive the function
Pair escapes() {
  Item i{1};
  Pair r{{&i, &i}, 1};
  return r;
}

// rules: STN-260, STN-172
// expect: not-stone: parameter 'b' has type Built (field 'p' of Built has type const Item *[2] (element type const Item *))
int with_constructor(Built b) { return b.p[0] != nullptr ? 1 : 0; }
