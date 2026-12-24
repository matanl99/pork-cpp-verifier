int* make_int(int x) { return new int(x); }
int* factory(int x) { return make_int(x); }
void drop(int* x) noexcept { delete x; }
void forward(int* x) noexcept { drop(x); }
void chain() {
  int* x = factory(3);
  forward(x);
}
void second() {
  int* x = factory(3);
  forward(x);
  delete x;
}
void conditional(int* x, bool b) {
  if (b) forward(x);
}
void accidental(int x) { forward(&x); }
void lost() { factory(3); }
