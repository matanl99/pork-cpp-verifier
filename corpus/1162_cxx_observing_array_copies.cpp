// STN-260: a local copy of a struct with `const T *p[N]` (`Pair q = r;`,
// the trivial copy constructor) and C++'s trivial operator= (`q = r;`)
// give p[*] the source's states: non-null when the source's is known so,
// or when it comes from the function's entry (then required of the
// caller); a call's result may hold anything.

struct Item {
  int n;
};

struct Pair {
  const Item* p[2];
  int k;
};

Pair made(const Item& i);

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int first(Pair r) { return r.p[0]->n; }

// rules: STN-260
// expect: stone
int copied(int a) {
  Item i{a};
  Pair r{{&i, &i}, 1};
  Pair q = r;
  return q.p[1]->n + first(q);
}

// rules: STN-260
// expect: stone
int assigned(int a) {
  Item i{a};
  Pair r{{&i, &i}, 1};
  Pair q{{&i, nullptr}, 1};
  q = r;
  return q.p[1]->n;
}

// rules: STN-260
// expect: stone: requires non-empty 'r.p[*]'
int copied_parameter(const Pair& r) {
  Pair q = r;
  return q.p[1]->n;
}

// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int copied_null(int a) {
  Item i{a};
  Pair r{{&i, nullptr}, 1};
  Pair q = r;
  return q.p[1]->n;
}

// rules: STN-260
// expect: not-stone: passes 'a temporary.p[*]', which may be empty, to 'first', which assumes it is not
int assigned_null(int a) {
  Item i{a};
  Pair r{{&i, nullptr}, 1};
  Pair q{{&i, &i}, 1};
  q = r;
  return first(q);
}

// rules: STN-260
// expect: not-stone: dereferences a pointer, which may be null
int copied_call(int a) {
  Item i{a};
  Pair q = made(i);
  return q.p[1]->n;
}

// rules: STN-260
// expect: not-stone: 'q' borrows 'i', which goes out of scope at line 84 while 'q' is used at line 85
int assigned_from_inner(int a) {
  Item j{a};
  Pair q{{&j, &j}, 1};
  {
    Item i{a};
    Pair r{{&i, &i}, 1};
    q = r;
  }
  return q.p[1]->n;
}
