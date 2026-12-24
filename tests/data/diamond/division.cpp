#include <array>
#include <span>

int remainders(int x, int y) { return x % 100 + y % 100; }
PORK_EQUIVALENT(remainders)
int parts(int x, int y) {
  const int p = x % 100;
  const int q = y % 100;
  return p + q;
}
PORK_EQUIVALENT(remainders)
int wrong_divisor(int x, int y) { return x % 100 + y % 99; }

int divide(int x, int y) { return x / 100 + y / 100; }
PORK_EQUIVALENT(divide)
int quotients(int x, int y) {
  const int p = x / 100;
  return p + y / 100;
}

using Array = std::array<int, 4>;
using Fixed = std::span<const int, 4>;

int array_ref(const Array& a) { return a[0] % 100 + a[1] % 100 + a[2] % 100 + a[3] % 100; }
PORK_EQUIVALENT(array_ref)
int array_sum(const Array& a) {
  int s = 0;
  for (int x : a) s += x % 100;
  return s;
}

int span_ref(Fixed a) { return a[0] % 100 + a[1] % 100 + a[2] % 100 + a[3] % 100; }
PORK_EQUIVALENT(span_ref)
int span_sum(Fixed a) {
  int s = 0;
  for (int x : a) s += x % 100;
  return s;
}

int mod_assign_ref(int x, int y) {
  x %= 100;
  y %= 100;
  return x + y;
}
PORK_EQUIVALENT(mod_assign_ref)
int mod_assign(int x, int y) {
  y %= 100;
  x %= 100;
  return x + y;
}

int div_assign_ref(int x, int y) {
  x /= 100;
  y /= 100;
  return x + y;
}
PORK_EQUIVALENT(div_assign_ref)
int div_assign(int x, int y) {
  y /= 100;
  x /= 100;
  return x + y;
}

unsigned high_ref(unsigned x) { return x % 0xffffffffu; }
PORK_EQUIVALENT(high_ref)
unsigned high(unsigned x) { return x % 0xffffffffu; }

int positive_ref(int x) { return x % 128; }
PORK_EQUIVALENT(positive_ref)
int positive(int x) { return x % 128; }

int negative_ref(int x) { return x % -128; }
PORK_EQUIVALENT(negative_ref)
int negative(int x) { return x % -128; }
