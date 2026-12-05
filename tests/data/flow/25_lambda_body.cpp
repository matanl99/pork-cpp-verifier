// P-46 (BRZ-7): en lokal lambdas kropp har ett eget flöde. Fångster per
// referens är utdataparametrar: det kroppen skriver på alla vägar skrivs
// helt, och resultatet beror bara på det kroppen läser. Oraklet kör.
struct Pair {
  int x;
  int y;
};

// flow: return <- b
// flow: no effect: the initialisation of 'r' at line 12
int overwrite(int a, int b) {
  int r = a;
  const auto f = [&r, b] { r = b; };
  f();
  return r;
}

// flow: return <- a, b
int overwrite_in_branch(int a, int b) {
  int r = a;
  const auto f = [&r, b] {
    if (b > 0) r = b;
  };
  f();
  return r;
}

// flow: return <- a, b
int call_in_branch(int a, int b) {
  int r = a;
  const auto f = [&r, b] { r = b; };
  if (b > 1) f();
  return r;
}

// flow: return <- a
int increment(int a) {
  int r = a;
  const auto f = [&r] { r = r + 1; };
  f();
  f();
  return r;
}

// flow: out <- b (always written)
void fill(int& out, int b) {
  const auto f = [&out, b] { out = b; };
  f();
}

// flow: out.x <- b (always written)
void field_only(Pair& out, int b) {
  const auto f = [&out, b] { out.x = b; };
  f();
}

// flow: return <- b
int argument(int a, int b) {
  const auto f = [a](int v) { return v; };
  return f(b);
}

// flow: return <- a, b
int by_value(int a, int b) {
  const auto f = [a](int v) { return v + a; };
  return f(b);
}
