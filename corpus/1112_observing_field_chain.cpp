// STN-172: a null test of an observing field reached through a
// parameter's one observing field (`c.r->p`) counts while that field is not
// changed: what it points to is one object.
#include <utility>

struct V { int n; };
struct Ref { const V* p; int k; };
struct Chain { const Ref* r; };

// rules: STN-172
// expect: stone
int chain(const Chain& c) { return c.r != nullptr && c.r->p != nullptr ? c.r->p->n : 0; }

// rules: STN-172
// expect: stone: requires non-null 'c'
int chain_ptr(const Chain* c) { return c->r != nullptr && c->r->p != nullptr ? c->r->p->n : 0; }

// rules: STN-172
// expect: stone
int chain_value(Chain c) { return c.r != nullptr && c.r->p != nullptr ? c.r->p->n : 0; }

struct Nest { Chain in; int k; };

// rules: STN-172
// expect: stone
int nested(const Nest& m) { return m.in.r != nullptr && m.in.r->p != nullptr ? m.in.r->p->n : 0; }

// The field points elsewhere before the read: tested again, it counts.
// rules: STN-172
// expect: stone
int retest(Chain& c, const Ref& o) {
  if (c.r != nullptr && c.r->p != nullptr) {
    c.r = &o;
    if (c.r->p != nullptr) return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int reassigned(Chain& c, const Ref& o) {
  if (c.r != nullptr && c.r->p != nullptr) {
    c.r = &o;
    return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int assigned_whole(Chain& c, const Chain& d) {
  if (c.r != nullptr && c.r->p != nullptr) {
    c = d;
    return c.r != nullptr ? c.r->p->n : 0;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int swapped(Chain& c, Chain& d) {
  if (c.r != nullptr && c.r->p != nullptr) {
    std::swap(c, d);
    return c.r != nullptr ? c.r->p->n : 0;
  }
  return 0;
}

// rules: STN-172
// expect: stone
void point(Chain& c, const Ref& o) { c.r = &o; }

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_call(Chain& c, const Ref& o) {
  if (c.r != nullptr && c.r->p != nullptr) {
    point(c, o);
    return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_lambda(Chain& c, const Ref& o) {
  if (c.r != nullptr && c.r->p != nullptr) {
    auto f = [&] { c.r = &o; };
    f();
    return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int nested_whole(Nest& m, const Ref& o) {
  if (m.in.r != nullptr && m.in.r->p != nullptr) {
    m.in = Chain{&o};
    return m.in.r->p->n;
  }
  return 0;
}

// Two pointer fields: what they point to is not one object.
struct Two { const Ref* r; const Ref* s; };

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int two(const Two& t) { return t.r != nullptr && t.s != nullptr && t.r->p != nullptr ? t.s->p->n : 0; }

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int two_same(const Two& t) { return t.r != nullptr && t.r->p != nullptr ? t.r->p->n : 0; }

struct MChain { Ref* r; };

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int written_through(MChain& c) {
  if (c.r != nullptr && c.r->p != nullptr) {
    c.r->p = nullptr;
    return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int written_through_copy(MChain& c) {
  if (c.r != nullptr && c.r->p != nullptr) {
    Ref* q = c.r;
    q->p = nullptr;
    return c.r->p->n;
  }
  return 0;
}

// A destructor is a call: one that points the field elsewhere runs at the
// end of a scope, of a full-expression, or of a reference that extends a
// temporary.
struct Reset {
  Chain& c;
  // rules: STN-172
  // expect: stone
  ~Reset() { c.r = nullptr; }
};

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_destructor(Chain& c) {
  if (c.r != nullptr && c.r->p != nullptr) {
    { Reset w{c}; }
    return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_temporary(Chain& c) {
  if (c.r != nullptr && c.r->p != nullptr) {
    Reset{c};
    return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_extended(Chain& c) {
  if (c.r != nullptr && c.r->p != nullptr) {
    {
      const Reset& w = Reset{c};
      (void)w;
    }
    return c.r->p->n;
  }
  return 0;
}

// A temporary in a condition is destroyed at the end of the condition,
// before the branch or the body runs.
// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_condition(Chain& c) {
  if (c.r != nullptr && c.r->p != nullptr) {
    if ((Reset{c}, true)) return c.r->p->n;
  }
  return 0;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_while_condition(Chain& c) {
  int t = 0;
  if (c.r != nullptr && c.r->p != nullptr) {
    while ((Reset{c}, t < 1)) t += c.r->p->n;
  }
  return t;
}

// rules: STN-172
// expect: stone
bool pass(const Reset& w, bool b) {
  (void)w;
  return b;
}

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_for_condition(Chain& c) {
  int t = 0;
  if (c.r != nullptr && c.r->p != nullptr) {
    for (int i = 0; pass(Reset{c}, i < 1); ++i) t += c.r->p->n;
  }
  return t;
}

// The temporary lives to the end of the return: the read comes first.
// rules: STN-172
// expect: stone
int before_temporary_ends(Chain& c) {
  if (c.r != nullptr && c.r->p != nullptr) return (Reset{c}, true) ? c.r->p->n : 0;
  return 0;
}
