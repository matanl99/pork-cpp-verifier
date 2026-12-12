// [complex.numbers], [template.valarray], [template.bitset]: values in the
// built-in std trust. The result of an operator on whole valarrays
// (std::_Expr) holds references to its operands and lives only inside the
// expression; bitset::reference and the valarray slices point into their
// object and are not trusted.
// std-trust: builtin
#include <bitset>
#include <complex>
#include <string>
#include <valarray>

// rules: STN-4
// expect: stone: assuming
double cplx(double r) {
  const std::complex<double> z(r, 1.0);
  const auto w = z * std::conj(z) + 1.0;
  return std::abs(z) + w.real() + std::norm(z) + std::arg(z) + std::sqrt(z).imag();
}
// rules: STN-4
// expect: stone: assuming
std::complex<double> rotate(const std::complex<double>& z, double angle) { return z * std::polar(1.0, angle); }

// rules: STN-4
// expect: stone: assuming
int varr(int x) {
  const std::valarray<int> v{x, 2, 3};
  const std::valarray<int> w = v * 2 + v;
  std::valarray<int> u(3);
  u = w - 1;
  u += v;
  return w.sum() + v.max() + u.min() + static_cast<int>(u.size());
}

// rules: STN-4
// expect: stone: assuming
int bits(unsigned x) {
  std::bitset<8> b(x);
  b.set(0);
  b.flip(1);
  b.set(2, false);
  const std::bitset<8> c = (b & std::bitset<8>(3)) | ~b;
  return static_cast<int>(b.count() + c.count()) + (b.test(2) ? 1 : 0) + (b.test(3) ? 1 : 0);
}
// rules: STN-4
// expect: stone: assuming
std::string bits_str(unsigned x) { return std::bitset<4>(x).to_string(); }

// A reference to an element is a loan of the array's storage (an owner,
// like std::vector): a resize ends it.
// rules: STN-62
// expect: stone: assuming
int element(std::valarray<int>& v) {
  const int& r = v[0];
  return r + v.sum();
}
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int element_resized(std::valarray<int>& v) {
  const int& r = v[0];
  v.resize(5);
  return r;
}

// Not Stone: the expression object kept in a variable would outlive the
// temporary 2 it refers to.
// rules: STN-4
// expect: not-stone: local variable 'e' has type
int kept(const std::valarray<int>& v) {
  auto e = v * 2;
  return e[0];
}
// rules: STN-4
// expect: not-stone: local variable 'e' has type
int kept_ref(const std::valarray<int>& v) {
  auto&& e = v * 2;
  return e[0];
}
// Not Stone: returned, it refers to the parameter and a temporary.
// rules: STN-4
// expect: not-stone: return type
auto returned(const std::valarray<int>& v) { return v * 2; }

// Not Stone: a slice points into the array.
// rules: STN-4
// expect: not-stone: expression of type const std::slice_array<int>
int sliced(std::valarray<int>& v) {
  v[std::slice(0, 2, 1)] = 7;
  return v[0];
}

// Not Stone: bitset::reference points into the bitset.
// rules: STN-4
// expect: not-stone: expression of type reference
int bit_ref(unsigned x) {
  std::bitset<8> b(x);
  b[1] = true;
  return static_cast<int>(b.count());
}

// Not Stone: a T the program writes, whose + writes a global, is code
// std::complex runs (STN-67).
int g_adds = 0;
struct Num {
  double v = 0;
  // rules: STN-22
  // expect: not-stone: uses variable 'g_adds' with static storage
  Num& operator+=(const Num& o) {
    ++g_adds;
    v += o.v;
    return *this;
  }
};
// rules: STN-67
// expect: not-stone: calls non-stone 'Num::operator+='
double user_t(const std::complex<Num>& a, const std::complex<Num>& b) { return (a + b).real().v; }
