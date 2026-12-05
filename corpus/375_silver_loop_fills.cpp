// pork-args: --silver
//
// P-30 b (SLV-97): en lokal array utan initierare börjar i C med ett
// godtyckligt värde. Loopen skriver varje element innan det läses (STN-17),
// så beviset ser loopens värden, inte startvärdet.

// rules: SLV-97, STN-75
// expect: silver
void fill3(int (&a)[3]) {
  for (int i = 0; i < 3; ++i) a[i] = i + 1;
}

// rules: SLV-97, STN-75
// expect: silver
int divide_by_filled(int v) {
  int a[4];
  for (int i = 0; i < 4; ++i) a[i] = i + 1;
  return v / a[0];
}
// rules: SLV-97, STN-75
// expect: silver
int divide_by_out(int v) {
  int a[3];
  fill3(a);
  return v / a[2];
}
// Loopen skriver 0 i a[0]: felet kommer från loopens värde.
// rules: SLV-97, STN-75
// expect: stone: not silver: division by zero
int divide_by_zero_element(int v) {
  int a[4];
  for (int i = 0; i < 4; ++i) a[i] = i;
  return v / a[0];
}
// rules: SLV-97, STN-17
// expect: silver
int last_index() {
  int last;
  for (int i = 0; i < 3; ++i) last = i;
  return 10 / (last + 1);
}
