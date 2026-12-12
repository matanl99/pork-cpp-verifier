// [rand]: the engines and distributions are values with a deterministic
// state; a std::random_device reads the operating system, as input (like
// std::cin). The parameters' preconditions (a <= b) are Silver's.
// std-trust: builtin
#include <random>
#include <vector>

// rules: STN-4
// expect: stone: assuming
int dice(unsigned seed) {
  std::mt19937 g(seed);
  std::uniform_int_distribution<int> d(1, 6);
  return d(g);
}

// rules: STN-4
// expect: stone: assuming
double several(unsigned seed) {
  std::mt19937_64 g(seed);
  std::normal_distribution<double> n(0.0, 1.0);
  std::bernoulli_distribution b(0.25);
  std::discrete_distribution<int> w({1.0, 2.0, 3.0});
  double x = n(g);
  if (b(g)) x += 1.0;
  int k = w(g);
  return x + k;
}

// An engine copied and kept in a struct is a value.
struct Sim {
  std::minstd_rand g;
  std::uniform_real_distribution<double> d;
};
// rules: STN-4
// expect: stone: assuming
double step(Sim& s) { return s.d(s.g); }
// rules: STN-4
// expect: stone: assuming
unsigned copied(unsigned seed) {
  std::default_random_engine g(seed);
  std::default_random_engine h = g;
  g.discard(3);
  return static_cast<unsigned>(h());
}

// std::random_device: input.
// rules: STN-171
// expect: stone: assuming input std::random_device
unsigned from_os() {
  std::random_device os;
  return os();
}
// rules: STN-171
// expect: stone: assuming
int seeded() {
  std::random_device os;
  unsigned seed = os();
  std::mt19937 g(seed);
  std::uniform_int_distribution<int> d(0, 7);
  return d(g);
}

// Not Stone: the device passed to std code, which would read the operating
// system unseen.
// rules: STN-171
// expect: not-stone: expression of type std::random_device
int draw_os() {
  std::random_device os;
  std::uniform_int_distribution<int> d(1, 6);
  return d(os);
}
// Not Stone: the device as a parameter.
// rules: STN-4
// expect: not-stone: parameter 'source' has type std::random_device &
unsigned by_ref(std::random_device& source) { return source(); }

// Not Stone: a generator the program writes, whose g() writes a global, is
// code the distribution runs (STN-67).
int g_calls = 0;
struct Counting {
  using result_type = unsigned;
  // rules: STN-4
  // expect: stone
  static constexpr unsigned min() { return 0; }
  // rules: STN-4
  // expect: stone
  static constexpr unsigned max() { return 0xffffffffu; }
  // rules: STN-22
  // expect: not-stone: uses variable 'g_calls' with static storage
  unsigned operator()() {
    ++g_calls;
    return 42;
  }
};
// rules: STN-67
// expect: not-stone: calls non-stone 'Counting::operator()'
int with_counting() {
  Counting c;
  std::uniform_int_distribution<int> d(1, 6);
  return d(c);
}

// Not Stone: two draws in one expression change the engine twice.
// rules: STN-21
// expect: not-stone: side effect inside expression
int two_draws(unsigned seed) {
  std::mt19937 g(seed);
  std::uniform_int_distribution<int> d(1, 6);
  return d(g) + d(g);
}

// Stone: a > b is a precondition of the distribution ([rand.dist.uni.int]),
// Silver's like an index.
// rules: STN-4
// expect: stone: assuming
int reversed(unsigned seed) {
  std::mt19937 g(seed);
  std::uniform_int_distribution<int> d(6, 1);
  return d(g);
}
