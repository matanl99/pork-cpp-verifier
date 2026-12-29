// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <limits>
#include <random>
#include <string>

// rules: STN-171, SLV-152
// expect: silver: assuming input std::random_device
unsigned sample() { return (std::random_device{})(); }

// rules: SLV-152
// expect: silver: assuming input std::random_device
unsigned divisor() { return 12u / (std::random_device()() | 1u); }

// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned may_be_zero() { return 12u / std::random_device{}(); }

// rules: SLV-152
// expect: silver: assuming input std::random_device
double literal_estimate() {
  std::random_device source{"default"};
  return source.entropy();
}

// rules: SLV-152
// expect: silver: assuming input std::random_device
unsigned at_most_width() {
  std::random_device source;
  double bits = source.entropy();
  return 12u / static_cast<unsigned>(bits <= std::numeric_limits<unsigned>::digits);
}

// Two draws can coincide, but there is no guarantee that they do.
// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned may_match() {
  unsigned a = std::random_device{}();
  unsigned b = std::random_device{}();
  return 12u / (a ^ b);
}

// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned may_differ() {
  unsigned a = std::random_device{}();
  unsigned b = std::random_device{}();
  return 12u / static_cast<unsigned>(a == b);
}

// rules: SLV-152
// expect: silver: assuming input std::random_device
unsigned guarded() {
  std::random_device source;
  unsigned a = source();
  if (a == 0) return 0;
  return 12u / a;
}

// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned next_draw() {
  std::random_device source;
  if (source() == 0) return 0;
  return 12u / source();
}

// rules: SLV-152
// expect: silver: assuming input std::random_device
double estimate() {
  std::random_device source;
  return (source).entropy();
}

// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned no_estimate() {
  std::random_device source;
  double bits = source.entropy();
  return 12u / static_cast<unsigned>(bits > 0.0);
}

// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned positive_estimate() {
  std::random_device source;
  double bits = source.entropy();
  return 12u / static_cast<unsigned>(bits == 0.0);
}

// rules: SLV-152
// expect: silver: assuming input std::random_device
unsigned nonnegative() {
  std::random_device source;
  double bits = source.entropy();
  return 12u / static_cast<unsigned>(bits >= 0.0);
}

// rules: STN-171
// expect: not-stone: token that is not a literal
double token_query(const std::string& token) {
  std::random_device source(token);
  return source.entropy();
}

// rules: STN-21
// expect: not-stone: side effect inside expression
unsigned unordered() { return std::random_device{}() + std::random_device{}(); }

// rules: STN-171
// expect: not-stone
double temporary_query() { return std::random_device{}.entropy(); }

struct Device {
  unsigned seed;
  // rules: SLV-152
  // expect: silver
  unsigned operator()() const { return seed; }
};

// rules: SLV-152
// expect: silver
unsigned user_device() {
  Device source{1};
  return 12u / source();
}

// rules: SLV-152
// expect: silver: assuming input std::random_device
unsigned with_token() {
  std::random_device source("default");
  return source();
}

// rules: SLV-152
// expect: stone: not silver: division by zero
unsigned same_call_site() {
  unsigned a = sample();
  unsigned b = sample();
  return 12u / static_cast<unsigned>(a == b);
}
