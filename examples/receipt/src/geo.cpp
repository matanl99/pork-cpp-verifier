#include "geo.hpp"

#include <pork/annotations.hpp>

long long span_between(int a, int b) {
  PORK_POST(long long r, r >= 0 && r <= 4294967295LL);
  long long d = static_cast<long long>(b) - a;
  return d < 0 ? -d : d;
}
