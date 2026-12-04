// En läsning genom en pekare läser det pekaren pekar på när läsningen sker,
// inte värdet när pekaren togs: flödet följer inte det och räknar inte
// funktionen (annars en falsk "no effect" för `a = 5`).

// flow: not computed: read through a pointer
int after_change(int a) {
  const int* p = &a;
  a = 5;
  return *p;
}

struct S {
  int x;
};

// flow: not computed: read through a pointer
int field_after_change(S s) {
  const S* p = &s;
  s.x = 5;
  return p->x;
}

// flow: not computed: read through a pointer
int either(int a, int b, bool c) {
  const int* p = c ? &a : &b;
  a = 1;
  return *p;
}

// En namngiven array som omvandlas till pekare är ingen läsning genom en pekare.
// flow: return <- i
int from_array(int i) {
  int t[3] = {1, 2, 3};
  return t[i];
}
