struct __attribute__((packed)) Pk { char c; int i; };
// rules: STN-245
// expect: stone
int read(const int* q) { return q ? *q : 0; }
// rules: STN-245
// expect: not-stone: packed field
int packed_local(Pk& p) { int* q = &p.i; return *q; }
// rules: STN-245
// expect: not-stone: packed field
int packed_write(Pk& p) { int* q = &p.i; *q = 7; return p.i; }
// rules: STN-245
// expect: not-stone: packed field
int packed_arg(Pk& p) { return read(&p.i); }
#pragma pack(push, 1)
struct Pp { char c; int i; };
#pragma pack(pop)
// rules: STN-245
// expect: not-stone: packed field
int pragma_local(Pp& p) { const int* q = &p.i; return *q; }
// rules: STN-245
// expect: stone
int get(const Pk& p) { return p.i; }
// rules: STN-245
// expect: stone
void put(Pk& p) { p.i = 1; }
struct __attribute__((packed)) Q {
  char c;
  struct In {
    int v;
    // rules: STN-245
    // expect: stone
    int get() const { return v; }
  } in;
};
// rules: STN-245
// expect: not-stone: packed field
int a7_this(const Q& q) { return q.in.get(); }
// rules: STN-245
// expect: not-stone: packed field
int range_address() {
  Pk a[2]{};
  for (auto& e : a) {
    const int* ptr = &e.i;
    return *ptr;
  }
  return 0;
}
struct A {
  int v = 0;
  // rules: STN-245
  // expect: stone
  int get() const { return v; }
};
#pragma pack(push, 1)
struct D2 : A {
  char c = 0;
};
struct P2 {
  char c;
  int i;
};
#pragma pack(pop)
struct Outer {
  char c = 0;
  D2 d;
};
// rules: STN-245
// expect: not-stone: packed base
int base_call() {
  Outer o;
  return o.d.get();
}
// rules: STN-245
// expect: not-stone: packed base
int base_field(Outer& o) {
  int* q = &o.d.v;
  *q = 1;
  return *q;
}
// rules: STN-245
// expect: not-stone: packed field
int binding(P2& p) {
  auto& [c, i] = p;
  int* q = &i;
  return *q;
}
// rules: STN-245
// expect: stone
int binding_value(P2& p) { auto& [c, i] = p; i = 3; return i; }
// rules: STN-245
// expect: not-stone: packed field
int binding_ref(P2& p) { auto& [c, i] = p; int& r = i; return r; }
// rules: STN-245
// expect: not-stone: packed field
int nested(const Q& q) { return q.c; }
struct Normal : A {};
// rules: STN-245
// expect: stone
int aligned_base(const Normal& n) { return n.get(); }
