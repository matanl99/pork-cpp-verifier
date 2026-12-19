// STN-218: a lambda with an explicit object parameter calls itself through
// it. Captures by copy are values of the closure; captures by reference and
// a non-const self with captures are rejected.
// std-trust: builtin

#include <vector>

// rules: STN-218
// expect: stone
int factorial(int n) {
  auto f = [](this auto self, int k) -> int { return k <= 1 ? 1 : k > 12 ? 0 : k * self(k - 1); };
  return f(n);
}

// rules: STN-218
// expect: stone
int depth(int n) {
  auto f = [](this const auto& self, int k) -> int { return k <= 0 ? 0 : 1 + self(k - 1); };
  return n > 100 || n < 0 ? 0 : f(n);
}

// rules: STN-218
// expect: stone
int floor_at(int n, int base) {
  auto f = [base](this auto self, int k) -> int { return k <= 0 ? base : self(k - 1); };
  return n > 100 ? 0 : f(n);
}

// rules: STN-218
// expect: stone: assuming
std::size_t first_zero(std::vector<int> v) {
  auto f = [v](this const auto& self, std::size_t i) -> std::size_t {
    return i >= v.size() || i > 100 || v[i] == 0 ? i : self(i + 1);
  };
  return f(0);
}

// The arguments after self are followed as for any call.
// rules: STN-218
// expect: stone
int count_down(int n) {
  auto f = [](this auto self, int& k) -> void {
    if (k > 0 && k < 100) {
      --k;
      self(k);
    }
  };
  int m = n;
  f(m);
  return m;
}

// rules: STN-218, STN-62
// expect: not-stone: loans: operands 'x' and 'x' of the call to
int same_object(int n) {
  auto f = [](this auto self, int& a, const int& b) -> int {
    a = b + 1;
    return a;
  };
  int x = n % 100;
  return f(x, x);
}

// rules: STN-218
// expect: not-stone: lambda with an explicit object parameter that captures by reference (STN-218)
int total(int n) {
  int acc = 0;
  auto f = [&acc](this auto self, int k) -> int {
    acc += k % 100;
    return k <= 0 ? acc : self(k - 1);
  };
  return n > 10 || n < 0 ? 0 : f(n);
}

// rules: STN-218
// expect: not-stone: lambda with captures and an explicit object parameter that is a non-const reference (state between calls, STN-218)
int through_reference(int n, int base) {
  auto f = [base](this auto& self, int k) -> int { return k <= 0 ? base : self(k - 1); };
  return n > 10 || n < 0 ? 0 : f(n);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"factorial", [] { return factorial(5) == 120 ? 0 : 1; }},
               {"depth", [] { return depth(7) == 7 ? 0 : 1; }},
               {"floor_at", [] { return floor_at(3, 9) == 9 ? 0 : 1; }},
               {"first_zero", [] { return first_zero({4, 5, 0, 2}) == 2 ? 0 : 1; }},
               {"count_down", [] { return count_down(6) == 0 ? 0 : 1; }})
#endif
