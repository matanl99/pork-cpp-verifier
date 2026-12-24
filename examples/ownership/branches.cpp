int early_return(bool early) {
  int* p = new int(42);
  if (early) {
    delete p;
    return 0;
  }
  int result = *p;
  delete p;
  return result;
}
int missing_return(bool early) {
  int* p = new int(42);
  if (early) return 0;
  delete p;
  return 1;
}
void duplicate(bool early) {
  int* p = new int(42);
  if (early) delete p;
  delete p;
}
void both(bool early) {
  int* p = new int(42);
  if (early) delete p;
  else delete p;
}
int mixed_read(bool early) {
  int* p = new int(42);
  int* q = p;
  if (early) delete p;
  int result = *q;
  delete p;
  return result;
}
void mixed_exit(bool early) {
  int* p = new int(42);
  if (early) delete p;
}
