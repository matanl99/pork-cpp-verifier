// P-30 b (STN-17): en array som en loop fyller har samma flöde som om den
// hade initierats och sedan skrivits över.
// flow: a[*] <- a[*], v (maybe written)
void fill3(int (&a)[3], int v) {
  for (int i = 0; i < 3; ++i) a[i] = v;
}

// flow: return <- v
int loop_fill(int v) {
  int a[4];
  for (int i = 0; i < 4; ++i) a[i] = v;
  return a[3];
}

// flow: return <- v
int initialised_fill(int v) {
  int a[4] = {};
  for (int i = 0; i < 4; ++i) a[i] = v;
  return a[3];
}

// flow: return <- v, w
int out_array(int v, int w) {
  int a[3];
  fill3(a, v);
  return a[2] + w;
}

// flow: return <- v
int loop_scalar(int v) {
  int last;
  for (int i = 0; i < 3; ++i) last = v;
  return last;
}
