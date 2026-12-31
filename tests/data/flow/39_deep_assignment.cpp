// BRZ-8: an implicit assignment of a value type copies its fields, at
// any depth of fields; a user operator= anywhere below keeps the old
// value's dependencies. tests/check_flow.py.
struct Cell {
  int v = 0;
  int w = 0;
};
struct Deep1 { Cell in; };
struct Deep2 { Deep1 in; };
struct Deep3 { Deep2 in; };
struct Deep4 { Deep3 in; };
struct Deep5 { Deep4 in; };
struct Deep6 { Deep5 in; };
struct Deep7 { Deep6 in; };
struct Deep8 { Deep7 in; };
struct Deep9 { Deep8 in; };
struct Deep10 { Deep9 in; };

// Ten levels of fields: the copy replaces the old value.
// flow: return <- x
// flow: no effect: the initialisation of 'a' at line 25
// flow: no effect: the initialisation of 'b' at line 26
// flow: no effect: the assignment to 'b.in.in.in.in.in.in.in.in.in.in.w' at line 28
int deep_copy(int x, int y) {
  Deep10 a;
  Deep10 b;
  b.in.in.in.in.in.in.in.in.in.in.v = x;
  b.in.in.in.in.in.in.in.in.in.in.w = y;
  a = b;
  return a.in.in.in.in.in.in.in.in.in.in.v;
}

// A user operator= ten levels down: the copy keeps the old value's
// dependencies, as at one level.
struct Kept {
  int v = 0;
  // flow: return <- o.v, this
  // flow: this.v <- o.v (always written)
  Kept& operator=(const Kept& o) {
    v = o.v;
    return *this;
  }
};
struct Mixed0 {
  Kept k;
  int w = 0;
};
struct Mixed1 { Mixed0 in; };
struct Mixed2 { Mixed1 in; };
struct Mixed3 { Mixed2 in; };
struct Mixed4 { Mixed3 in; };
struct Mixed5 { Mixed4 in; };
struct Mixed6 { Mixed5 in; };
struct Mixed7 { Mixed6 in; };
struct Mixed8 { Mixed7 in; };
struct Mixed9 { Mixed8 in; };
struct Mixed10 { Mixed9 in; };

// flow: return <- x, y
int deep_user_copy(int x, int y) {
  Mixed10 a;
  Mixed10 b;
  b.in.in.in.in.in.in.in.in.in.in.k.v = x;
  b.in.in.in.in.in.in.in.in.in.in.w = y;
  a = b;
  return a.in.in.in.in.in.in.in.in.in.in.w;
}
