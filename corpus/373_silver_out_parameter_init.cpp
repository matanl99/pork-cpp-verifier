// pork-args: --silver
//
// P-30 (SLV-97): `P p;` utan initierare börjar i C med ett godtyckligt värde,
// aldrig ett oinitierat objekt. Stone (STN-17) har uteslutit varje läsning före
// en skrivning, så beviset ser aldrig värdet.

#include <pork/annotations.hpp>

struct P {
  int x;
  int y;
};

// rules: STN-17
// expect: silver
void set_out(int& out, int v) { out = v; }
// rules: STN-17
// expect: silver
void make_p(P& p, int v) {
  p.x = v;
  p.y = 2;
}

// rules: STN-17
// expect: silver
int out_scalar(int v) {
  int x;
  set_out(x, v);
  return x;
}
// rules: SLV-97, STN-17
// expect: silver
int out_struct(int v) {
  PORK_PRE(v < 1000 && v > -1000);
  P p;
  make_p(p, v);
  return p.x + p.y;
}
// rules: SLV-97, STN-17
// expect: silver
int fields_by_hand(int v) {
  PORK_PRE(v < 1000 && v > -1000);
  P p;
  p.y = v;
  p.x = 1;
  return p.x * p.y;
}
// Godtyckligt värde i början, men varje läsning kommer efter en skrivning:
// beviset hittar inget fel att tillskriva startvärdet.
// rules: SLV-97, STN-17
// expect: stone: not silver: arithmetic overflow
int overflow_after_init(int v) {
  P p;
  make_p(p, v);
  return p.x + p.y;
}
