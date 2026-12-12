// STN-79: a generic lambda that is given itself and calls it reaches its
// own operator() again: recursion through a parameter. It is rejected with a
// reason instead of being followed. Lambdas that return lambdas over several
// levels are checked once per instance.

// rules: STN-79
// expect: not-stone: lambda calls itself through a parameter
int countdown(int n) {
  auto step = [](auto self, int k) -> int { return k > 0 ? self(self, k - 1) : 0; };
  return step(step, n);
}

// rules: STN-79
// expect: not-stone: lambda calls itself through a parameter
int depth_by_reference(int n) {
  int seen = 0;
  auto walk = [&seen](int k, auto& again) -> void {
    seen += 1;
    if (k > 0) again(k - 1, again);
  };
  walk(n, walk);
  return seen;
}

// rules: STN-79
// expect: stone
int nested_adders(int a) {
  auto outer = [](int x) {
    return [x](int y) {
      return [x, y](int z) { return x + y + z; };
    };
  };
  return outer(a)(2)(3);
}
