int* fresh(int x) { return new int(x); }
void release(int* p, bool fail) {
  delete p;
  if (fail) throw 1;
}
void early(int* p, bool fail) {
  if (fail) throw 1;
  delete p;
}
bool argument();
void safe(bool fail) { release(fresh(1), fail); }
void local(bool fail) {
  int* p = fresh(1);
  release(p, fail);
}
void unsafe() { release(fresh(1), argument()); }
void before(bool fail) { early(fresh(1), fail); }
