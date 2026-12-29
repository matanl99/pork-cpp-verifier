// std-trust: builtin
#include <pork/annotations.hpp>
#include <random>

// rules: BRZ-2, STN-171
// expect: bronze: assuming input std::random_device
unsigned direct() {
  PORK_DEPENDS_RESULT();
  return std::random_device{}();
}

// rules: BRZ-2
// expect: bronze: assuming input std::random_device
unsigned grouped(unsigned mask) {
  PORK_DEPENDS_RESULT(mask);
  return (std::random_device{})() & mask;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on mask
// expect-violation
unsigned missing(unsigned mask) {
  PORK_DEPENDS_RESULT();
  return std::random_device()() ^ mask;
}

// rules: BRZ-2
// expect: bronze: assuming input std::random_device
unsigned separate(unsigned seed) {
  PORK_DEPENDS_RESULT(seed);
  unsigned a = std::random_device{}();
  unsigned b = std::random_device{}();
  return a ^ b ^ seed;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on choose
// expect-violation
unsigned select_draw(bool choose) {
  PORK_DEPENDS_RESULT();
  if (choose) return std::random_device{}();
  return 42u;
}

// The draw may throw before out is overwritten.
// rules: BRZ-2
// expect: stone: not bronze: out depends on x
// expect-violation
unsigned partial(unsigned x, unsigned& out) {
  PORK_DEPENDS_RESULT();
  PORK_DEPENDS(out);
  out = x;
  unsigned r = std::random_device{}();
  out = 0;
  return r;
}

// rules: BRZ-2, STN-171
// expect: bronze: assuming input std::random_device
unsigned seeded(unsigned x) {
  PORK_DEPENDS_RESULT(x);
  std::mt19937 gen(std::random_device{}());
  return gen() ^ x;
}

// rules: STN-21
// expect: not-stone
unsigned two_effects() {
  return std::random_device{}() ^ std::random_device{}();
}

// rules: STN-171
// expect: not-stone
unsigned token() {
  return std::random_device("default")();
}
