// pork-args: --silver
//
// SLV-243: std::shuffle is translated only with an engine of <random>;
// a generator of the program and std::ranges::shuffle are not yet.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <random>

// A uniform random bit generator of the program ([rand.req.urng]).
struct Counter {
  using result_type = unsigned int;
  // rules: SLV-243
  // expect: silver
  static constexpr result_type min() { return 0; }
  // rules: SLV-243
  // expect: silver
  static constexpr result_type max() { return 15; }
  result_type n = 0;
  // rules: SLV-243
  // expect: silver
  result_type operator()() {
    n = (n + 1) % 16;
    return n;
  }
};

// rules: SLV-243
// expect: stone: not silver (not supported yet): Silver does not handle std::shuffle with a generator that is not an engine of <random>
int own_generator(Counter& g) {
  std::array<int, 4> a{1, 2, 3, 4};
  std::shuffle(a.begin(), a.end(), g);
  return 12 / a[3];
}

// rules: SLV-243
// expect: stone: not silver (not supported yet): Silver does not handle call to trusted member function 'std::ranges::__shuffle_fn::operator()
int ranges_form(std::mt19937& g) {
  std::array<int, 4> a{1, 2, 3, 4};
  std::ranges::shuffle(a, g);
  return 12 / a[3];
}
