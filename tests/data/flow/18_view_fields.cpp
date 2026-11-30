// En egen struct med ett fält som är en vy (std::span<T>) skriver någon
// annanstans, som en pekare: en skrivning genom fältet når anroparens data.
#include <span>

struct HS {
  std::span<unsigned> s;
};
struct Wrap {
  HS h;
};
struct Derived : HS {};

// flow: not computed: parameter 'c' can write elsewhere (pointer, iterator or view)
void set_in(HS c) {
  if (!c.s.empty()) c.s[0] = 1;
}

// flow: not computed: parameter 'w' can write elsewhere (pointer, iterator or view)
void set_nested(Wrap w) {
  if (!w.h.s.empty()) w.h.s[0] = 1;
}

// flow: not computed: parameter 'd' can write elsewhere (pointer, iterator or view)
void set_base(Derived d) {
  if (!d.s.empty()) d.s[0] = 1;
}

struct Plain {
  unsigned a[2];
};

// flow: return <- p.a[*]
unsigned plain(Plain p) {
  return p.a[0] + p.a[1];
}
