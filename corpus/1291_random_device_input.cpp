// std-trust: builtin
#include <random>

// rules: STN-171
// expect: stone: assuming input std::random_device
unsigned sample() { return std::random_device{}(); }

// rules: STN-171
// expect: stone: assuming input std::random_device
unsigned grouped() { return (std::random_device{})(); }

// rules: STN-171
// expect: stone: assuming input std::random_device
unsigned relay() { return sample(); }

// rules: STN-171, STN-145
// expect: stone: assuming input std::random_device
unsigned seeded() {
  std::mt19937 engine(std::random_device{}());
  return engine();
}

// rules: STN-171, STN-21
// expect: stone: assuming input std::random_device
unsigned masked() { return std::random_device()() & 31u; }

// rules: STN-171
// expect: stone: assuming input std::random_device
double estimate() {
  std::random_device source;
  return (source).entropy();
}

// rules: STN-171
// expect: stone: assuming input std::random_device
unsigned separated() {
  unsigned first = std::random_device{}();
  unsigned second = std::random_device{}();
  return first ^ second;
}

// rules: STN-21
// expect: not-stone: side effect inside expression
unsigned unsequenced() {
  return std::random_device{}() ^ std::random_device{}();
}

// rules: STN-21
// expect: not-stone: side effect inside expression
unsigned mixed() {
  std::random_device source;
  return source() + std::random_device{}();
}

// rules: STN-171
// expect: not-stone
unsigned token() { return std::random_device("default")(); }

// rules: STN-171
// expect: not-stone
double temporary_query() { return std::random_device{}.entropy(); }

unsigned consume(std::random_device&&);

// rules: STN-171
// expect: not-stone: expression of type std::random_device
unsigned passed_on() { return consume(std::random_device{}); }

// rules: STN-171
// expect: not-stone
const std::random_device& escape() {
  std::random_device source;
  return source;
}

// rules: STN-171
// expect: not-stone
double alias() {
  const auto& source = std::random_device{};
  return source.entropy();
}
