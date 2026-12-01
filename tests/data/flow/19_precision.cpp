// Precision för BRZ-7 (F-16): konstanta index i lokala arrayer är egna
// platser, en kopia av en hel struct går del för del, och en const-metod
// läser bara det den läser. Oraklet prövar att inget verkligt beroende
// försvinner när konstanta och okända index blandas.

#include <pork/annotations.hpp>

struct P {
  int x;
  int y;
  // flow: return <- this.y
  int get_y() const { return y; }
};

// flow: return <- a
// flow: no effect: the assignment to 'arr[1]' at line 19
int const_elements(int a, int b) {
  int arr[2] = {a, 0};
  arr[1] = b;
  return arr[0];
}

// Ett okänt index kan vara 1.
// flow: return <- a, b, i
int unknown_then_const(int a, int b, int i) {
  PORK_PRE(i >= 0 && i < 2);
  int arr[2] = {0, 0};
  arr[1] = b;
  arr[i] = a;
  return arr[1];
}

// Flödet ser beroenden, inte värden: b * 0 räknas.
// flow: return <- a, b, i
int unknown_read(int a, int b, int i) {
  PORK_PRE(i >= 0 && i < 2);
  int arr[2] = {0, 0};
  arr[0] = a;
  arr[1] = b * 0;
  return arr[i];
}

// flow: return <- a, b, i
int unknown_read_both(int a, int b, int i) {
  PORK_PRE(i >= 0 && i < 2);
  int arr[2] = {0, 0};
  arr[0] = a;
  arr[1] = b;
  return arr[i];
}

// flow: return <- b
// flow: no effect: the initialisation of 't' at line 55
int copy_field(int a, int b) {
  P t{a, 0};
  t.y = b;
  const P u = t;
  return u.y;
}

// flow: return <- a
// flow: no effect: the assignment to 't.y' at line 65
int copy_other_field(int a, int b) {
  P t{a, 0};
  t.y = b;
  const P u = t;
  return u.x;
}

// flow: return <- b
// flow: no effect: the initialisation of 't' at line 73
int getter(int a, int b) {
  P t{a, 0};
  t.y = b;
  return t.get_y();
}

// Kopia av en array med konstant index skrivet: hela arrayen följer med.
// flow: return <- a, b
int copy_array(int a, int b) {
  P q[2] = {{a, a}, {0, 0}};
  q[1].y = b;
  P r = q[1];
  return r.y + q[0].x;
}

// Utdata: elementen har kvar out[*] (parametrar får inga konstanta index).
// flow: out[*] <- a, out[*] (maybe written)
void output_element(int (&out)[2], int a) {
  out[1] = a;
}

// En egen kopieringskonstruktor kan blanda delarna: kopian läses hel.
struct Swap {
  int v = 0;
  int w = 0;
  // flow: this.v <- nothing (always written)
  // flow: this.w <- nothing (always written)
  Swap() = default;
  // flow: this.v <- o.w (always written)
  // flow: this.w <- o.v (always written)
  Swap(const Swap& o) : v(o.w), w(o.v) {}
};

// flow: return <- a, b
int swap_copy(int a, int b) {
  Swap c;
  c.v = a;
  c.w = b;
  const Swap d = c;
  return d.v;
}

// flow: return <- c.v
int take_swap(Swap c) { return c.v; }

// flow: return <- a, b
int swap_by_value(int a, int b) {
  Swap c;
  c.v = a;
  c.w = b;
  return take_swap(c);
}
