// STN-17, per part: a struct or array local without initializer, given to
// one out-argument call (`T&`, or `&x` to a `T*`), needs from the callee
// only the parts that its later uses need. The callee's summary names the
// parts it writes on every normal return (an array field written element
// by element is not written, and is no error in the callee). A local
// passed to two such calls, a whole copy of the local, and a callee that
// reads a part before writing it, keep the old rule.

struct S {
  int a;
  int b;
};

struct A {
  int d[4];
  int n;
};

// rules: STN-17
// expect: stone
void writes_a(S& out) { out.a = 1; }

// rules: STN-17
// expect: stone: requires non-null 'out'
void writes_a_through(S* out) { out->a = 1; }

// rules: STN-17
// expect: stone
void three_of_four(A& out) {
  for (int i = 0; i < 3; ++i) out.d[i] = i;
  out.n = 3;
}

// rules: STN-17
// expect: stone
void a_on_one_path(S& out, bool c) {
  if (c) out.a = 1;
  out.b = 2;
}

// rules: STN-17
// expect: stone
void reads_a(S& out) { out.b = out.a; }

// rules: STN-17
// expect: stone
int reads_written(int v) {
  S x;
  writes_a(x);
  return x.a + v;
}

// rules: STN-17
// expect: stone
int reads_written_through() {
  S x;
  writes_a_through(&x);
  return x.a;
}

// rules: STN-17
// expect: stone
int reads_count() {
  A x;
  three_of_four(x);
  return x.n;
}

// rules: STN-17
// expect: stone
int writes_the_rest() {
  S x;
  writes_a(x);
  x.b = 2;
  return x.a + x.b;
}

// rules: STN-17
// expect: stone
int reads_on_one_path(bool c) {
  S x;
  writes_a(x);
  if (c) return x.a;
  return 0;
}

// rules: STN-17
// expect: stone
int reads_b_of_one_path(bool c) {
  S x;
  a_on_one_path(x, c);
  return x.b;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'writes_a', which may return without writing all of 'out'
int reads_unwritten() {
  S x;
  writes_a(x);
  return x.b;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'writes_a_through', which may return without writing all of 'out'
int reads_unwritten_through() {
  S x;
  writes_a_through(&x);
  return x.b;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'three_of_four', which writes single elements of 'out.d' (only a loop that fills it counts)
int reads_last_element() {
  A x;
  three_of_four(x);
  return x.d[3];
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'a_on_one_path', which may return without writing all of 'out'
int reads_a_of_one_path(bool c) {
  S x;
  a_on_one_path(x, c);
  return x.a;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'writes_a', which may return without writing all of 'out'
S copies_whole() {
  S x;
  writes_a(x);
  return x;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'writes_a', which may return without writing all of 'out'
int two_calls() {
  S x;
  writes_a(x);
  writes_a(x);
  return x.a;
}

// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'reads_a', which reads 'out.a' before writing it
int callee_reads_first() {
  S x;
  reads_a(x);
  return x.b;
}
