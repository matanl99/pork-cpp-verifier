// En läsning genom en pekare läser det pekaren pekar på när läsningen sker,
// inte värdet när pekaren togs (annars en falsk "no effect" för `a = 5`).
// Målen följs per pekarvariabel (`&plats`, nullptr,
// `?:`, en pekarparameter som aldrig tilldelas), och läsningen beror på
// målens värden då plus pekarens eget värde. Pekarens värde är bara
// vilket objekt (index, villkor), inte målets värde när adressen togs: här
// läses 5, inte a.

// flow: return <- nothing
int after_change(int a) {
  const int* p = &a;
  a = 5;
  return *p;
}

struct S {
  int x;
};

// flow: return <- s
int field_after_change(S s) {
  const S* p = &s;
  s.x = 5;
  return p->x;
}

// flow: return <- b, c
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

// En pekarparameter som aldrig tilldelas: platsen är parametern (BRZ-2).
// flow: return <- p
int from_param(const int* p) {
  if (p == nullptr) return 0;
  return *p;
}

// Ett metodanrop genom en pekare läser målet nu (hål före 2026-12-05: bara q).
struct G {
  int v;
  // flow: return <- this.v
  int get() const { return v; }
};
// flow: return <- b
int method_after_change(int a, int b) {
  G x{a};
  const G* q = &x;
  x.v = b;
  return q->get();
}

// En referens bunden till *q skulle ta värdet nu: inte följt.
// flow: not computed: read through a pointer
int reference_to_target(int a, int b) {
  int x = a;
  const int* q = &x;
  const int& r = *q;
  x = b;
  return r;
}

// En pekare kopierad från en annan lokal pekare: målet följs inte.
// flow: not computed: read through a pointer
int copied_pointer(int a) {
  const int* q = &a;
  const int* r = q;
  return *r;
}

// Pekarens värde lämnas vidare till ett anrop: målets värde vid anropet
// följer med (förut ett hål, x = b räknades som utan verkan).
// flow: return <- p
int read_via(const int* p) {
  return p != nullptr ? *p : 0;
}
// flow: return <- b
// flow: no effect: the initialisation of 'x' at line 89
int passed_on(int a, int b) {
  int x = a;
  const int* q = &x;
  x = b;
  return read_via(q);
}

// A `const T*` from a function of the program points into its arguments
// (STN-11): the read takes the arguments' values when it happens.
struct Box {
  int v;
  int w;
  // flow: return <- this.v
  const int* first() const { return &v; }
};

// flow: return <- b.w
const int* pick_w(const Box& b) { return &b.w; }

// flow: return <- x, x.w
int through_call(Box x) {
  const int* q = pick_w(x);
  return *q;
}

// The pointer's value from the call counts what pick_w read (x.w = a):
// more than which object, never less.
// flow: return <- a, b
int through_call_changed(int a, int b) {
  Box x{a, a};
  const int* q = pick_w(x);
  x.w = b;
  return *q;
}

// flow: return <- x, x.v
int through_method(Box x) {
  const int* q = x.first();
  x.w = 3;
  return *q;
}
