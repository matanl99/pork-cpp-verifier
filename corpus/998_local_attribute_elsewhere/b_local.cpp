// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int marks(int x) {
  [[gnu::noipa]] int marked(int);
  return x;
}
// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int declares(int x) {
  int unmarked(int);
  return unmarked(x);
}
