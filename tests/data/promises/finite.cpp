#include <bit>
#include <cmath>
#include <cstdint>
int from_bits(std::uint64_t u) {
  double d = std::bit_cast<double>(u);
  if (std::isnan(d) || d > 1000.0 || d < -1000.0) return 0;
  return static_cast<int>(d);
}
int only_integer(int x) { return x; }
int calls_float(std::uint64_t u) { return from_bits(u); }
