// Anrop till funktioner i en annan TU med en lokal utan initierare som
// T&-argument (STN-17, P-30): faktat om parametern avgör.
#include "lib.hpp"

// rules: STN-17
// expect: stone
int scalar_other_tu() {
  int x;
  set_one(x);
  return x;
}
// rules: STN-15, STN-17
// expect: stone
int struct_other_tu(int v) {
  P p;
  fill_all(p, v);
  return p.y;
}
// rules: STN-15, STN-17
// expect: not-stone: local variable 'p' without initializer is passed to 'fill_half', which may return without writing all of 'p'
int half_other_tu(int v) {
  P p;
  fill_half(p, v);
  return p.y;
}
// Ingen kropp någonstans: inget faktum.
// rules: STN-17
// expect: not-stone: local variable 'x' without initializer is passed to 'declared_only', which is not analysed
int no_body() {
  int x;
  declared_only(x);
  return x;
}
