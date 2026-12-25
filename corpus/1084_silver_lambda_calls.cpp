// pork-args: --silver
//
// SLV-2: a lambda a function writes and calls is translated at each of the
// function's calls of it, with the values of that call. A run-time error
// that only one call reaches is found there. Shield (SHD-15) rests on
// this: a lambda that stays in the function that writes it is covered by
// that function's proof.

// std-trust: builtin
#include <array>
#include <climits>

// rules: SLV-2
// expect: stone: not silver (error): division by zero in 100 / y
int div_at_call(int x) {
  auto d = [](int y) { return 100 / y; };
  return d(x - x);
}

// rules: SLV-2
// expect: stone: not silver (error): arithmetic overflow on signed + in y + 1
int second_call() {
  auto g = [](int y) { return y + 1; };
  return g(1) + g(INT_MAX);
}

// rules: SLV-2
// expect: stone: not silver (error): arithmetic overflow on signed + in *n + 1
int by_reference() {
  int n = INT_MAX;
  auto inc = [&] { ++n; };
  inc();
  return n;
}

// rules: SLV-2
// expect: stone: not silver (error): division by zero in 10 / y
int called_where_written(int x) {
  return [](int y) { return 10 / y; }(x - x);
}

// rules: SLV-2
// expect: stone: not silver (error): division by zero in 1000 / y
int one_branch(int x) {
  auto d = [](int y) { return 1000 / y; };
  if (x == 37) return d(x - 37);
  return d(1);
}

// rules: SLV-2
// expect: stone: not silver (error): precondition of 'std::array::operator[]': index < size()
int last_iteration(const std::array<int, 4>& a) {
  auto at = [&a](unsigned i) { return a[i] % 8; };
  int s = 0;
  for (unsigned i = 0; i <= 4; ++i) s += at(i);
  return s;
}

// rules: SLV-2
// expect: silver
int every_call_proved(int x) {
  auto d = [](int y) { return y / 2; };
  return d(x) + d(x / 4);
}

// rules: SLV-2
// expect: silver: assuming std::array
int every_iteration_proved(const std::array<int, 4>& a) {
  auto at = [&a](unsigned i) { return a[i] % 8; };
  int s = 0;
  for (unsigned i = 0; i < 4; ++i) s += at(i);
  return s;
}
