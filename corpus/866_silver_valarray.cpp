// pork-args: --silver
// std-trust: builtin
//
// A local std::valarray<int> as a sequence of its elements.

#include <cassert>
#include <valarray>

// rules: SLV-185
// expect: silver: assuming
bool members() {
  std::valarray<int> v{3, 1, 2};
  std::valarray<int> w(7, 3);
  std::valarray<int> z(2);
  w += v;
  v *= 2;
  std::valarray<int> r = v.cshift(1);
  const bool ok = v.size() == 3 && v.min() == 2 && v.max() == 6 && w[0] == 10 && z.sum() == 0 && r[2] == 6 &&
                  v.shift(-1)[0] == 0 && v.shift(1)[2] == 0;
  assert(ok);
  return ok;
}

// rules: SLV-185
// expect: silver: assuming
bool resized() {
  std::valarray<int> v{1, 2};
  v.resize(3, 5);
  const bool ok = v[0] == 5 && v.size() == 3;
  assert(ok);
  return ok;
}

// rules: SLV-185
// expect: stone: not silver: precondition of 'std::valarray::sum': size() > 0
int sum_of_empty() {
  std::valarray<int> v;
  return v.sum();
}

// rules: SLV-185
// expect: stone: not silver: precondition of 'std::valarray::operator[]': n < size()
int index_past(unsigned i) {
  std::valarray<int> v(4);
  return v[i];
}

// rules: SLV-185
// expect: stone: not silver: arithmetic overflow
int sum_overflows() {
  std::valarray<int> v{2147483647, 1};
  return v.sum();
}

// rules: SLV-185
// expect: stone: not silver (not supported): cannot translate to C: std::valarray parameter (not translated yet)
int size_of_a_parameter(const std::valarray<int>& v) {
  return static_cast<int>(v.size());
}

// rules: SLV-185
// expect: stone: not silver (not supported): cannot translate to C: std::valarray used other than through its members
int free_operator() {
  std::valarray<int> a{1}, b{2};
  std::valarray<int> c = a + b;
  return c[0];
}
