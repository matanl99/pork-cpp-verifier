// STN-17, STN-260: in C++, an aggregate that is the same struct as one of
// C (no bases, nothing virtual, no default member initializers, trivial
// default construction and copies) is written field by field as in C: a
// local without an initializer, a nested struct field written whole with
// the trivial operator=, the out-pointer form, an observing pointer field.

struct Point { int x; int y; };
struct Box { Point corner; int depth; };
struct Item { int n; };
struct View { const Item *item; int count; };
struct Seeded { int a = 1; int b; };
struct Root { int a; };
struct Leaf : Root { int b; };

// rules: STN-17, STN-260
// expect: stone: requires non-null 'out'
void fill_box(Box *out, Point p) {
  out->corner = p;
  (*out).depth = 4;
}

// rules: STN-17, STN-260
// expect: stone
int box_by_pointer(Point p) {
  Box b;
  fill_box(&b, p);
  return b.corner.y == b.depth;
}

// rules: STN-17, STN-260, STN-172
// expect: stone: requires non-null 'out'
void point_at(View *out, const Item *item) {
  out->item = item;
  out->count = 1;
}

// rules: STN-17, STN-260, STN-172
// expect: stone
int view_by_pointer(int a) {
  Item i = {a};
  View v;
  point_at(&v, &i);
  return v.item != nullptr ? v.item->n : 0;
}

// rules: STN-17, STN-260
// expect: stone
int box_field_by_field(int a) {
  Box b;
  b.corner = Point{a, 2};
  b.depth = 3;
  return b.corner.x == b.depth;
}

// rules: STN-17, STN-260
// expect: not-stone: writes a field of 'b.corner' before 'b.corner' is written whole
int inner_field_first(int a) {
  Box b;
  b.corner.x = a;
  b.corner = Point{a, 2};
  b.depth = 3;
  return b.depth;
}

// rules: STN-17, STN-260
// expect: not-stone: reads 'b.corner' before writing it
int corner_unwritten(int a) {
  Box b;
  b.depth = a;
  return b.corner.x;
}

// rules: STN-17, STN-260, STN-172
// expect: not-stone: reads 'v.item' before writing it
int item_unwritten(int a) {
  View v;
  v.count = a;
  return v.item != nullptr ? v.item->n : 0;
}

// A default member initializer: no struct of C.
// rules: STN-17
// expect: not-stone: field 'b' of Seeded is not initialized
int seeded(int a) {
  Seeded s;
  s.b = a;
  return s.a + s.b;
}

// A base: no struct of C.
// rules: STN-17
// expect: not-stone: local variable 'l' is not initialized
int with_base(int a) {
  Leaf l;
  l.a = a;
  l.b = a;
  return l.b;
}
