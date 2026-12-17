// A lambda with an explicit object parameter (C++23 deducing this) is not
// mutable, but its call operator is not const either. It is rejected for
// what it is, like an explicit object member function (STN-40).

// rules: STN-40
// expect: not-stone: lambda with an explicit object parameter (not supported yet)
int recursive_sum(int n) {
  auto sum = [](this auto self, int k) -> int { return k <= 0 ? 0 : k + self(k - 1); };
  return sum(n);
}

// rules: STN-40
// expect: not-stone: lambda with an explicit object parameter (not supported yet)
int by_reference_self() {
  auto twice = [](this const auto& self, int k) { return 2 * k; };
  return twice(3);
}

// A mutable lambda keeps its own reason.
// rules: STN-40
// expect: not-stone: mutable lambda (state between calls)
int counter() {
  int n = 0;
  auto next = [n]() mutable { return ++n; };
  next();
  return next();
}

// An ordinary lambda is unchanged.
// rules: STN-40
// expect: stone
int plain(int k) {
  auto twice = [](int x) { return 2 * x; };
  return twice(k);
}
