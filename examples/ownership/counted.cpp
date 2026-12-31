// STN-244 and SLV-242: element writes and the counted for on a local
// array owner of arithmetic elements.
int fill(int x) {
  int* a = new int[10]{};
  a[0] = x;
  a[9] += 1;
  int result = a[0];
  delete[] a;
  return result;
}
int sum(unsigned n) {
  int* a = new int[n]{};
  int s = 0;
  for (unsigned i = 0; i < n; ++i) s += a[i];
  delete[] a;
  return s;
}
void count_up(unsigned n, long x) {
  long* a = new long[n]{};
  for (unsigned i = 0; i < n; ++i) {
    long v = a[i];
    if (x) a[i] = x;
    else a[i] = v;
  }
  delete[] a;
}
int count_down(int n) {
  int* a = new int[8]{};
  int s = 0;
  for (int i = n; i >= 0; --i) s += a[i];
  delete[] a;
  return s;
}
int unchecked(unsigned i) {
  int* a = new int[4]{};
  int v = a[i];
  delete[] a;
  return v;
}
void negative(int n) {
  int* a = new int[n]{};
  delete[] a;
}
void too_long(unsigned long n) {
  double* a = new double[n]{};
  delete[] a;
}
int dead_loan(int x) {
  int* a = new int[4]{};
  const int& r = a[0];
  int v = r;
  a[0] = x;
  v += a[0];
  delete[] a;
  return v;
}
int live_reference(int x) {
  int* a = new int[4]{};
  const int& r = a[0];
  a[0] = x;
  int v = r;
  delete[] a;
  return v;
}
int live_pointer(int x) {
  int* a = new int[4]{};
  const int* b = &a[1];
  a[1] = x;
  int v = *b;
  delete[] a;
  return v;
}
void through_copy(int x) {
  int* a = new int[4]{};
  int* q = a;
  q[0] = x;
  delete[] a;
}
int through_address(unsigned i) {
  int* a = new int[4]{};
  const int* b = &a[0];
  int v = b[i];
  delete[] a;
  return v;
}
void counter_written(unsigned n) {
  int* a = new int[n]{};
  for (unsigned i = 0; i < n; ++i) i = 0;
  delete[] a;
}
void nested(unsigned n) {
  int* a = new int[n]{};
  for (unsigned i = 0; i < n; ++i)
    for (unsigned j = 0; j < n; ++j) a[j] = 1;
  delete[] a;
}
void leaves(unsigned n) {
  int* a = new int[n]{};
  for (unsigned i = 0; i < n; ++i)
    if (a[i]) break;
  delete[] a;
}
void postfix(unsigned n) {
  int* a = new int[n]{};
  for (unsigned i = 0; i < n; i++) a[i] = 1;
  delete[] a;
}
void in_outer_loop(unsigned n) {
  for (unsigned k = 0; k < n; ++k) {
    int* a = new int[n]{};
    for (unsigned i = 0; i < n; ++i) a[i] = 1;
    delete[] a;
  }
}
int after_release(unsigned n) {
  int* a = new int[n]{};
  delete[] a;
  int s = 0;
  for (unsigned i = 0; i < n; ++i) s += a[i];
  return s;
}
int scalar_owner(int x) {
  int* p = new int(x);
  int s = 0;
  s = *p;
  delete p;
  return s;
}
