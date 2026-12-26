// STN-172: an observing pointer field is known non-null after a test or
// an assignment of something that is not null. The test counts through a
// pointer parameter the function never changes (`r->p != nullptr`), as it
// does through a reference, and a braced initializer that gives the field
// `&x` counts as such an assignment, also in a nested struct.

struct V {
  int n;
};
struct Ref {
  const V* p;
  int k;
};
struct Two {
  Ref in;
  const V* q;
};

// rules: STN-172
// expect: stone: requires non-null 'r'
int through_pointer(const Ref* r) { return r->p != nullptr ? r->p->n : 0; }

// rules: STN-172
// expect: stone: requires non-null 'r'
int through_star(const Ref* r) { return (*r).p != nullptr ? (*r).p->n : 0; }

// rules: STN-172
// expect: stone: requires non-null 'r'
int other_field_written(Ref* r) {
  if (r->p == nullptr) return 0;
  r->k = 1;
  return r->p->n;
}

// rules: STN-172
// expect: stone
int braced(int a) {
  V v{a};
  Ref r{&v, 1};
  return r.p->n;
}

// rules: STN-172
// expect: stone
int nested(int a) {
  V v{a};
  Two t{{&v, 1}, &v};
  return t.in.p->n + t.q->n;
}

// --- still may be null ------------------------------------------------------

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int reassigned(const Ref* r, const Ref* q) {
  if (r->p == nullptr) return 0;
  r = q;
  return r->p->n;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int cleared(Ref* r) {
  if (r->p == nullptr) return 0;
  r->p = nullptr;
  return r->p->n;
}

// rules: STN-172
// expect: stone
void clear(Ref& r) { r.p = nullptr; }

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int call_between(Ref* r) {
  if (r->p == nullptr) return 0;
  clear(*r);
  return r->p->n;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int other_parameter(const Ref* r, const Ref* q) { return r->p != nullptr ? q->p->n : 0; }

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int braced_null() {
  Ref r{nullptr, 1};
  return r.p->n;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int braced_parameter(const V* w) {
  Ref r{w, 1};
  return r.p->n;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int braced_then_null(int a) {
  V v{a};
  Ref r{&v, 1};
  r.p = nullptr;
  return r.p->n;
}

// Two pointers to one object that is changed: the caller is rejected.
// rules: STN-172, STN-62
// expect: stone: requires non-null 'r', 'q'
int two_pointers(Ref* r, Ref* q) {
  if (r->p == nullptr) return 0;
  q->p = nullptr;
  return r->p->n;
}

// rules: STN-172, STN-62
// expect: not-stone: loans: operands 'x' and 'x' of the call to 'two_pointers' may be the same object and one is changed
int same_object(Ref x) { return two_pointers(&x, &x); }
