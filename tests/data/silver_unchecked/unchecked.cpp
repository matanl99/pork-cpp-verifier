// SLV-150: a function without a proof of its own names the checks of its
// code that are not done, under its verdict line.
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

// The loop runs up to 1000 rounds, beyond the model's loop bound: the
// overflow check of the sum is done only within the model.
int half_sum(int n) {
  PORK_PRE(n >= 0 && n <= 1000);
  int s = 0;
  for (int i = 0; i < n; ++i) s += i;
  return s / 2;
}

// Too hard for the prover within a second at 128 elements: no answer, and
// none of the checks is done. The step depends on the data, so the loop is
// unrolled, not proved by induction.
int scramble(std::span<const std::uint32_t> a, int seed) {
  std::uint32_t h = static_cast<std::uint32_t>(seed);
  for (std::size_t i = 0; i < a.size(); i += 1 + (h & 1u)) {
    h = (h ^ a[i]) * 16777619u;
    h = h * h + (h >> 3) * (a[i] | 1u);
  }
  int k = static_cast<int>(h % 1000u) - 500;
  return seed / (k == 0 ? 1 : k);
}

struct Pair {
  int a{0};
  int b{0};
};

// Not translated to C: there is no program to list the checks from.
Pair* same(Pair& p) { return &p; }

// A finding is an answer: nothing is left unchecked.
int divide(int a, int b) { return a / b; }
