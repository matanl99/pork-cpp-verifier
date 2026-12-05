// P-47 (BRZ-7): en klammerinitiering av ett aggregat ger varje fält sitt
// eget element. Oraklet kör funktionerna och ser att beroendena räcker.
struct Pair {
  int x;
  int y;
};
struct Nest {
  Pair p;
  int c;
};
struct Base {
  int x;
};
struct Derived : Base {
  int y;
};

// flow: return <- b
int brace_field(int a, int b) {
  const Pair s{a, b};
  return s.y;
}

// flow: return <- a
int swapped(int a, int b) {
  const Pair s1{a, b};
  const Pair s2{s1.y, s1.x};
  return s2.y;
}

// flow: return <- a, c
int nested(int a, int b, int c) {
  const Nest t{{a, b}, c};
  return t.p.x + t.c;
}

// flow: return <- a
int base_part(int a, int b) {
  const Derived d{{a}, b};
  return d.x;
}

// Elementen läser målet: hela listan (a och b) för båda fälten.
// flow: return <- a, b
int assign_reads_target(int a, int b) {
  Pair s{a, b};
  s = Pair{s.y, s.x};
  return s.x;
}

// En utdata som skrivs i sin helhet sammanfattas som en plats (outputs() i
// core/Flow.cpp): fälten var för sig syns inte för anroparen, som före P-47.
// flow: out <- a, b (always written)
void assign_output(Pair& out, int a, int b) {
  out = Pair{b, a};
}

// flow: return <- b
int temporary(int a, int b) { return Pair{a, b}.y; }
