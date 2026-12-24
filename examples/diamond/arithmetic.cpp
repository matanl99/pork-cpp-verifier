#include <pork/annotations.hpp>

unsigned sum_products(unsigned x, unsigned y, unsigned z) {
  return x * z + y * z;
}

PORK_EQUIVALENT(sum_products)
unsigned factored(unsigned x, unsigned y, unsigned z) {
  return (x + y) * z;
}
