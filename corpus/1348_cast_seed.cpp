// std-trust: builtin
// STN-145: a call given by value to a constructor runs to its end before
// the constructor starts, also through a conversion between numbers
// written as a cast.
#include <cstdint>
#include <random>

// rules: STN-145
// expect: stone: assuming input std::random_device
std::uint64_t seeded_static_cast() {
  std::random_device source;
  using Seed = std::mt19937_64::result_type;
  std::mt19937_64 generator(static_cast<Seed>(source()));
  return generator();
}

// rules: STN-145
// expect: stone: assuming input std::random_device
std::uint64_t seeded_functional_cast() {
  std::random_device source;
  using Seed = std::mt19937_64::result_type;
  std::mt19937_64 generator{Seed(source())};
  return generator();
}

// rules: STN-145
// expect: stone: assuming input std::random_device
std::uint64_t seeded_c_cast() {
  std::random_device source;
  using Seed = std::mt19937_64::result_type;
  std::mt19937_64 generator((Seed)source());
  return generator();
}

// Two conversions in a row.
// rules: STN-145
// expect: stone: assuming input std::random_device
std::uint64_t seeded_twice_converted() {
  std::random_device source;
  std::mt19937_64 generator(static_cast<std::uint64_t>(std::uint32_t(source())));
  return generator();
}

// --- Rejected ---

// Two draws in one expression stay rejected.
// rules: STN-145
// expect: not-stone: side effect inside expression: call to 'std::random_device::operator()'
unsigned seeded_from_two_draws() {
  std::random_device source;
  std::mt19937 generator(static_cast<unsigned>(source()) + source());
  return generator();
}
