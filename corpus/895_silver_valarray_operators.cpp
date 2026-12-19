// pork-args: --silver
// std-trust: builtin
//
// SLV-185: the free operators +, - and * of std::valarray, element-wise, with
// the precondition that two valarrays have the same size, where a valarray
// is made or assigned from them.

#include <valarray>

// rules: SLV-185
// expect: silver: assuming
int sum_of_two() {
  std::valarray<int> a{1, 2};
  std::valarray<int> b{3, 4};
  std::valarray<int> c = a + b;
  return 10 / (c[1] - 5);
}

// rules: SLV-185
// expect: silver: assuming
int scaled_then_shifted() {
  std::valarray<int> a{1, 2};
  std::valarray<int> c(2);
  c = a * 2 - 1;
  return 10 / (c[0] + c[1] - 3);
}

// rules: SLV-185, SLV-6
// expect: stone: not silver: division by zero
int value_on_the_left() {
  std::valarray<int> a{1, 2};
  std::valarray<int> c = 10 - a;
  return 100 / (c[0] - 9);
}

// rules: SLV-185
// expect: stone: not silver: precondition of 'std::valarray::operator+': the valarrays have the same size
int sizes_differ() {
  std::valarray<int> a{1, 2};
  std::valarray<int> b{3};
  std::valarray<int> c = a + b;
  return static_cast<int>(c.size());
}

// rules: SLV-185, SLV-6
// expect: stone: not silver: arithmetic overflow
int element_overflows(int x) {
  std::valarray<int> a{x, 1};
  std::valarray<int> c = a * 2;
  return c[0];
}
