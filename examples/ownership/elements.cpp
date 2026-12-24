int two(unsigned i) {
  int* p = new int[4]{};
  const int& a = p[0];
  const int* b = &p[i];
  int x = a;
  int y = *b;
  delete[] p;
  return y;
}
int stale() {
  int* p = new int[4]{};
  int* q = &p[1];
  int* r = q;
  delete[] p;
  return *r;
}
void inner() {
  int* p = new int[4]{};
  int* q = &p[1];
  delete[] q;
}
int old_ref() {
  int* p = new int[4]{};
  const int& a = p[0];
  delete[] p;
  return a;
}
