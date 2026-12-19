// pork::stone on a declaration in one unit requires Stone of the
// definition in another (STN-45), whichever unit comes first: `first` is
// marked here and defined in b.cpp, `second` the other way round.

[[clang::annotate("pork::stone")]] int first();

// rules: STN-45
// expect: not-stone: calls non-stone 'first'
int run_first() { return first(); }

// rules: STN-45
// expect-violation
// expect: not-stone
int second() {
  static int value = 0;
  return ++value;
}
