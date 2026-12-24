int* create(int x) { return new int(x); }
void destroy(int* p) noexcept { delete p; }
int read(const int* p) { return *p; }

int direct() {
  destroy(create(1));
  return 0;
}

int direct_new(int x) {
  int y = x;
  destroy(new int(y));
  destroy(create(y));
  return y;
}

void destroy_throwing(int* p) { delete p; }
int throwing() {
  destroy_throwing(create(1));
  return 0;
}

void maybe(int* p, bool b) noexcept {
  if (b) delete p;
}
int half(bool b) {
  maybe(create(1), b);
  return 0;
}

int leak() { return read(create(1)); }

int uninitialized() {
  destroy(new int);
  return 0;
}

int after(int x) {
  destroy(create(x));
  int* q = create(x);
  return read(q);
}
