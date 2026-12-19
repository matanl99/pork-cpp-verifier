// The definition of `first`, and the mark of `second` (see a.cpp).

[[clang::annotate("pork::stone")]] int second();

// rules: STN-45
// expect-violation
// expect: not-stone
int first() {
  static int value = 0;
  return ++value;
}
