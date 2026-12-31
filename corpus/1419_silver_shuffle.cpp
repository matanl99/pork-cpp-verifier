// pork-args: --silver
//
// SLV-243: std::shuffle(first, last, g) with an engine of <random> makes
// the range any permutation of its elements ([alg.random.shuffle]); the
// engine is opaque state (SLV-238).

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>
#include <random>
#include <vector>

// The elements stay the elements: each is one of 1..4.
// rules: SLV-243
// expect: silver: assuming
int none_zero(std::mt19937& g) {
  std::array<int, 4> a{1, 2, 3, 4};
  std::shuffle(a.begin(), a.end(), g);
  return 12 / a[3];
}

// Any permutation: the 0 can end up last, which it was not before.
// rules: SLV-243
// expect: stone: not silver (error): division by zero
int zero_may_move(std::mt19937& g) {
  std::array<int, 4> a{0, 1, 2, 3};
  std::shuffle(a.begin(), a.end(), g);
  return 12 / a[3];
}

// rules: SLV-243
// expect: silver: assuming std::vector size <= 16
void whole_vector(std::vector<int>& order, std::minstd_rand& rng) {
  std::shuffle(order.begin(), order.end(), rng);
}

struct Card {
  int rank;
};

// Class elements are exchanged whole.
// rules: SLV-243
// expect: silver: assuming
int cards(std::mt19937& g) {
  std::array<Card, 3> deck{Card{1}, Card{2}, Card{3}};
  std::shuffle(deck.begin(), deck.end(), g);
  return 6 / deck[0].rank;
}

// rules: SLV-243
// expect: stone: not silver (error): division by zero
int cards_with_zero(std::mt19937& g) {
  std::array<Card, 3> deck{Card{1}, Card{0}, Card{3}};
  std::shuffle(deck.begin(), deck.end(), g);
  return 6 / deck[0].rank;
}

// A temporary engine, its seed evaluated once.
// rules: SLV-243
// expect: silver: assuming
int temporary_engine() {
  std::array<int, 2> a{2, 5};
  std::shuffle(a.begin(), a.end(), std::minstd_rand{17});
  assert(a[0] + a[1] == 7);
  return a[0];
}

// A temporary engine with a seed that is computed.
// rules: SLV-243
// expect: stone: not silver (error): arithmetic overflow on signed +
int temporary_engine_seed(int seed) {
  std::array<int, 3> a{1, 2, 3};
  std::shuffle(a.begin(), a.end(), std::mt19937(seed + 1));
  return a[0];
}
