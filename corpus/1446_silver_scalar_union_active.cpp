// STN-268, SLV-254: Silver keeps the active member of each scalar union.
// A whole store makes a member active; a read, a read-modify-write, a
// binding and a store to a part need it active. Inputs may have any member
// active; PORK_ACTIVE names it in a contract.
// pork-args: --silver
#include <cstdint>
#include <pork/annotations.hpp>

enum class Tag : unsigned char { i, d };
union U {
  int i;
  double d;
};

// Without an invariant an input Num may have d active under Tag::i.
class Num {
 public:
  // rules: SLV-254
  // expect: silver
  static Num of_int(int v) { return Num{Tag::i, U{.i = v}}; }
  // rules: SLV-254
  // expect: stone: not silver (error): read of union member 'i' while 'd' is active
  int as_int() const { return tag_ == Tag::i ? u_.i : 0; }

 private:
  // rules: SLV-254
  // expect: silver
  Num(Tag t, U u) : tag_(t), u_(u) {}
  Tag tag_;
  U u_;
};

class Checked {
 public:
  // rules: SLV-254
  // expect: silver
  static Checked of_dbl(double v) { return Checked{Tag::d, U{.d = v}}; }
  // rules: SLV-254
  // expect: silver
  int as_int() const { return tag_ == Tag::i ? u_.i : 0; }
  // rules: SLV-254
  // expect: silver
  void set(int v) {
    u_.i = v;
    tag_ = Tag::i;
  }
  // rules: SLV-254
  // expect: silver
  PORK_INVARIANT(tag_ == Tag::i ? PORK_ACTIVE(u_.i) : PORK_ACTIVE(u_.d));

 private:
  // rules: SLV-254
  // expect: silver
  Checked(Tag t, U u) : tag_(t), u_(u) { PORK_PRE(t == Tag::i ? PORK_ACTIVE(u.i) : PORK_ACTIVE(u.d)); }
  Tag tag_;
  U u_;
};

// An anonymous member, initialised by a member initializer.
class Var {
 public:
  // rules: SLV-254, STN-268
  // expect: silver
  explicit Var(int a) : is_int_(true), i(a) {}
  // rules: SLV-254
  // expect: silver
  int get() const { return is_int_ ? i : 0; }
  // rules: SLV-254
  // expect: silver
  PORK_INVARIANT(is_int_ ? PORK_ACTIVE(i) : PORK_ACTIVE(d));

 private:
  bool is_int_;
  union {
    int i;
    double d;
  };
};

// std::bit_cast is the defined form.
// rules: SLV-254, STN-268
// expect: stone: not silver (error): read of union member 'f' while 'u' is active
float pun(std::uint32_t b) {
  union {
    std::uint32_t u;
    float f;
  } x{};
  x.u = b;
  return x.f;
}

// rules: SLV-254
// expect: silver
int whole(int a) {
  U u{.d = 1.0};
  u.i = a;
  return u.i;
}

// rules: SLV-254
// expect: stone: not silver (error): read of union member 'i' while 'd' is active
int compound(int a) {
  U u{.d = 1.0};
  u.i += a;
  return u.i;
}

struct P {
  int x;
  int y;
};
union V {
  P p;
  int k[2];
};

// rules: SLV-254
// expect: stone: not silver (error): store to part of union member 'p' while 'k' is active
int part(int a) {
  V v{.k = {1, 2}};
  v.p.x = a;
  return v.p.x;
}

// rules: SLV-254
// expect: silver
int part_ok(int a) {
  V v{.p = {1, 2}};
  v.p.x = a;
  return v.p.x == a ? v.p.y : 0;
}

// rules: SLV-1
// expect: silver
int seen(const int& r) { return r; }

// rules: SLV-254
// expect: stone: not silver (error): read of union member 'i' while 'd' is active
int bind_inactive() {
  U u{.d = 2.0};
  return seen(u.i);
}

// rules: SLV-254
// expect: silver
U copy(U u) { return u; }

// rules: SLV-254
// expect: silver
int via_copy(int a) {
  U u{.i = a};
  U w = copy(u);
  return w.i;
}

// rules: SLV-254
// expect: silver
int pre_active(U u) {
  PORK_PRE(PORK_ACTIVE(u.i));
  return u.i;
}

// rules: SLV-254
// expect: silver
U post_active(int a) {
  PORK_POST(U r, PORK_ACTIVE(r.d));
  return U{.d = static_cast<double>(a)};
}

union W {
  double d;
  int i = 7;
};

// rules: SLV-254
// expect: silver
int member_init() {
  W w{};
  U u{};
  return w.i + u.i;
}

// rules: SLV-254
// expect: not-stone: PORK_ACTIVE names a member of a scalar union
int not_a_member(int a) {
  PORK_PRE(PORK_ACTIVE(a));
  return a;
}

// rules: SLV-254
// expect: stone: not silver (not supported yet): Silver does not handle PORK_ACTIVE outside a contract yet
int in_body(U u) {
  if (PORK_ACTIVE(u.i)) return 1;
  return 0;
}
