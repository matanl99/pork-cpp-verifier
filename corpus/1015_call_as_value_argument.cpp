// A call given as a value to a free function or a constructor runs to its
// end before the outer call starts ([expr.call]/8); the outer call reads
// only its result. Its side effect is the only one when the other
// arguments reach nothing it names (STN-145).

// std-trust: builtin

#include <random>

struct Gen {
  int state = 0;
  int count = 0;
};

// rules: STN-1
// expect: stone
int next(Gen& g) {
  g.state = g.state * 3 + 1;
  ++g.count;
  return g.state;
}

// rules: STN-1
// expect: stone
int add(int a, int b) { return a + b; }

// rules: STN-1
// expect: stone
int keep(const int& a) { return a; }

struct Point {
  int x;
  // rules: STN-1
  // expect: stone
  explicit Point(int v) : x(v) {}
};

// rules: STN-145
// expect: stone
int with_literal(Gen& g) { return add(next(g), 1); }

// rules: STN-145
// expect: stone
int as_const_ref(Gen& g) { return keep(next(g)); }

// rules: STN-145
// expect: stone
int into_constructor(Gen& g) {
  Point p(next(g));
  return p.x;
}

// rules: STN-145
// expect: stone
int nested(Gen& g) { return add(add(next(g), 1), 2); }

// The usual seeding of an engine.
// rules: STN-145
// expect: stone: assuming input std::random_device
int roll() {
  std::random_device rd;
  std::mt19937 gen(rd());
  std::uniform_int_distribution<int> dist(1, 6);
  return dist(gen);
}

// The other argument reads what the call changes.
// rules: STN-145, STN-21
// expect: not-stone: side effect inside expression: call to 'next' modifies its arguments (the expression also reads 'g.count'
int reads_field(Gen& g) { return add(next(g), g.count); }

// rules: STN-145, STN-21
// expect: not-stone: side effect inside expression: call to 'next' modifies its arguments (two calls with side effects in one expression
int twice(Gen& g) { return add(next(g), next(g)); }
