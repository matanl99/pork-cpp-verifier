int copy_read(int x) {
  int* p = new int(x);
  const int* q = p;
  const int* r = q;
  int result = *r;
  delete p;
  return result;
}
int reference_read(int x) {
  int* p = new int(x);
  const int& r = *p;
  int result = r;
  delete p;
  return result;
}
int copy_expired() {
  int* p = new int(42);
  int* q = p;
  int* r = q;
  delete p;
  return *r;
}
int reference_expired() {
  int* p = new int(42);
  int& r = *p;
  delete p;
  return r;
}
void delete_alias() {
  int* p = new int(42);
  int* q = p;
  delete q;
}
