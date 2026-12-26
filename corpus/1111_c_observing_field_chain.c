// STN-172, STN-260: in C, `c->r->p` tested through a parameter's one
// observing field counts until the field or the whole struct is assigned,
// or a call.
struct V { int n; };
struct Ref { const struct V *p; int k; };
struct Chain { const struct Ref *r; };

// rules: STN-172, STN-260
// expect: stone: requires non-null 'c'
int chain(const struct Chain *c) { return c->r != 0 && c->r->p != 0 ? c->r->p->n : 0; }

// rules: STN-172, STN-260
// expect: stone
int chain_value(struct Chain c) { return c.r != 0 && c.r->p != 0 ? c.r->p->n : 0; }

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int assigned_whole(struct Chain *c, struct Chain d) {
  if (c->r != 0 && c->r->p != 0) {
    *c = d;
    return c->r != 0 ? c->r->p->n : 0;
  }
  return 0;
}

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int literal(struct Chain *c, const struct Ref *o) {
  if (c->r != 0 && c->r->p != 0) {
    *c = (struct Chain){o};
    return c->r->p->n;
  }
  return 0;
}

// rules: STN-172, STN-260
// expect: stone: requires non-null 'c'
void point(struct Chain *c, const struct Ref *o) { c->r = o; }

// rules: STN-172, STN-260
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_call(struct Chain *c, const struct Ref *o) {
  if (c->r != 0 && c->r->p != 0 && o != 0) {
    point(c, o);
    return c->r->p->n;
  }
  return 0;
}
