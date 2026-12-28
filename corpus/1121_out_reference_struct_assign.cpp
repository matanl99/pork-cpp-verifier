// A `T&` out parameter of a struct may be written whole with `out = e`
// (STN-17): the implicit trivial copy or move assignment writes every
// field after the right operand is evaluated, as for a local and as
// `*out = e` through an out pointer.

struct Point {
  int x;
  int y;
};

// rules: STN-17
// expect: stone
void set_whole(Point& out) { out = Point{1, 2}; }

// rules: STN-17
// expect: stone
int read_after_whole() {
  Point p;
  set_whole(p);
  return p.x + p.y;
}

// rules: STN-17
// expect: stone
void copy_into(Point& out, const Point& from) { out = from; }

// rules: STN-17
// expect: stone
int read_after_copy(const Point& from) {
  Point p;
  copy_into(p, from);
  return p.y;
}

// rules: STN-17
// expect: stone
void set_empty(Point& out) { out = {}; }

// rules: STN-17
// expect: stone
int read_after_empty() {
  Point p;
  set_empty(p);
  return p.x;
}

// --- Still rejected ---

// rules: STN-17
// expect: stone
void set_if(Point& out, bool c) {
  if (c) out = Point{1, 2};
}

// rules: STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'set_if', which may return without writing all of 'out'
int read_after_one_path(bool c) {
  Point p;
  set_if(p, c);
  return p.x;
}

// rules: STN-17
// expect: stone
void set_from_self(Point& out) { out = Point{out.y, 1}; }

// rules: STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'set_from_self', which reads 'out.y' before writing it
int read_after_self() {
  Point p;
  set_from_self(p);
  return p.x;
}

// rules: STN-17
// expect: stone
void set_self(Point& out) { out = out; }

// rules: STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'set_self', which reads 'out' before writing it
int read_after_self_copy() {
  Point p;
  set_self(p);
  return p.y;
}
