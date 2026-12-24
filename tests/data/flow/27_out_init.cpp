// STN-17: en lokal utan initierare som får sitt värde genom en
// utparameter har samma flöde som om den initierats och sedan skrivits över.
// `P p;` med trivial konstruktor initierar inget (ingen BRZ-7-anteckning).
struct P {
  int x;
  int y;
};

// flow: out <- v (always written)
void set_out(int& out, int v) { out = v; }

// flow: p.x <- v (always written)
// flow: p.y <- w (always written)
void make_p(P& p, int v, int w) {
  p.x = v;
  p.y = w;
}

// flow: return <- v
int out_scalar(int v) {
  int x;
  set_out(x, v);
  return x;
}

// flow: return <- v
// flow: no effect: the initialisation of 'x' at line 29
int initialised_first(int v) {
  int x = 0;
  set_out(x, v);
  return x;
}

// flow: return <- w
int out_struct(int v, int w) {
  P p;
  make_p(p, v, w);
  return p.y;
}

// flow: return <- v, w
int fields(int v, int w) {
  P p;
  p.x = v;
  p.y = w;
  return p.x + p.y;
}

// flow: return <- p.x
int assigned_copy(P p) {
  P q;
  q = p;
  return q.x;
}

// flow: return <- a.y, b.y, first
int assigned_choice(P a, P b, bool first) {
  P q;
  if (first) q = a;
  else q = b;
  return q.y;
}

// flow: return <- a.x, b.x, c
int choice_copy(P a, P b, bool c) {
  P q = c ? a : b;
  return q.x;
}

// flow: return <- a.y, b.y, c
int choice_assign(P a, P b, bool c) {
  P q;
  q = c ? a : b;
  return q.y;
}

// flow: return <- a.x, b.x, c
int choice_field(const P& a, const P& b, bool c) {
  return (c ? a : b).x;
}
