int* create(int x) { return new int(x); }
int use_factory(int x) {
  int* p = create(x);
  int result = *p;
  delete p;
  return result;
}
void ignore_factory() { create(1); }
int* borrow(int* x) { return x; }
void borrowed_delete(int* x) {
  int* p = borrow(x);
  delete p;
}
int* mixed(bool b, int* x) {
  if (b) return x;
  return new int(1);
}
