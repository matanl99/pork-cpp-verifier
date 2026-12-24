#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
int double_bits(double x) {
  auto bits = std::bit_cast<std::uint64_t>(x);
  return 10 / (int((bits >> 52) & 0x7ff) - 1024);
}
int float_bits(float x) {
  auto bits = std::bit_cast<std::uint32_t>(x);
  return 10 / (int((bits >> 23) & 0xff) - 128);
}
float from_bits(unsigned n) {
  if (n != 0x40000000u) return 0.0f;
  return 1.0f / (std::bit_cast<float>(n) - 2.0f);
}
int sign(double x) { return 10 / (std::signbit(x) ? 0 : 1); }
double magnitude(double x, double s) { return 1.0 / (std::copysign(x, s) + 3.0); }
double inverse_square(double x) { return 1.0 / std::pow(x, 2); }
long cell(double x) { return 100 / std::lround(x); }
double least(double a, double b) {
  double m = std::numeric_limits<double>::infinity();
  if (a < m) m = a;
  if (b < m) m = b;
  return 1.0 / m;
}
float least_float(float a) {
  float m = -std::numeric_limits<float>::infinity();
  return (a > m ? a : m) / a;
}
double difference(double x) {
  double top = std::numeric_limits<double>::infinity();
  return (top - top) + x;
}
double carried(double x) {
  double top = std::numeric_limits<double>::infinity();
  double more = top + 1.0;
  return x < more ? x : 0.0;
}
double cotangent(double x) { return 1.0 / std::tan(x); }
double declared(double y, double x) { return 1.0 / std::atan2(y, x); }
double secant(double x) { return 1.0 / std::cos(x); }
