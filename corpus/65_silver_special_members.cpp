// pork-args: --silver
// SLV-40: a user-provided copy constructor is called where it runs; an
// implicit copy of an enclosing object that would run it is not translated.
struct Copied {
  int v = 0;
  // rules: SLV-40
  // expect: silver
  Copied() = default;
  // rules: SLV-40
  // expect: stone: not silver: arithmetic overflow on signed +
  Copied(const Copied& o) : v(o.v + 1) {}
};
struct Outer {
  Copied c;
};

// C would copy Outer bitwise, C++ runs Copied(const Copied&), which may
// overflow: not translated.
// rules: SLV-40
// expect: stone: not silver: cannot translate to C: implicit copy or move of Outer, which runs a user-provided copy or move constructor
int enclosing_copy(int x) {
  Outer o{};
  o.c.v = x;
  Outer p = o;
  return p.c.v - o.c.v;
}

struct Plain {
  int n = 0;
  // rules: SLV-5
  // expect: stone: not silver: arithmetic overflow on signed +
  Plain& operator+=(const Plain& o) {
    n = n + o.n;
    return *this;
  }
};

// rules: SLV-2
// expect: stone: not silver: cannot translate to C: local reference to Plain::operator+=
int bind_result() {
  Plain a{1};
  Plain b{2};
  Plain& r = (a += b);
  return r.n;
}
