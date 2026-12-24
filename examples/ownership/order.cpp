int later(int x);
int first(int x) { return later(x); }
int later(int x) {
  int* owner = new int(x);
  int result = *owner;
  delete owner;
  return result;
}
int separate(int x) {
  int* owner = new int(x);
  return *owner;
}
