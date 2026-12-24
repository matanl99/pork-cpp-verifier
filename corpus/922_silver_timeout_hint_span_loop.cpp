// pork-args: --silver --silver-auto=false --silver-timeout=1 --silver-eva=false --vector-bound=64
//
// SLV-89: a loop over a span ends within the model's sizes (SLV-81), so the
// reason after a timeout does not point to a precondition for it: the
// sizes here are already fixed, and more time is the advice.

// std-trust: builtin
#include <array>
#include <cassert>
#include <numeric>
#include <span>

// rules: SLV-81
// expect: silver: assuming std::span size <= 64
// expect[esbmc]: silver: assuming std::span size <= PTRDIFF_MAX / element size
void paint(std::span<int> part) {
  for (int& x : part) x = 1;
}

// rules: SLV-89
// expect: stone: not silver (no answer): prover failed: cbmc timed out after 1 s (raise --silver-timeout)
// expect[esbmc]: stone: not silver (no answer): prover failed: esbmc timed out after 1 s (raise --silver-timeout)
int split(unsigned k) {
  if (k > 64) return -1;
  std::array<int, 64> a{};
  std::span<int> s(a);
  paint(s.first(k));
  paint(s.subspan(k));
  int n = std::accumulate(a.begin(), a.end(), 0);
  assert(n == 64);
  return n;
}

// A loop over integers runs as often as the inputs say: the reason still
// points to a precondition.
// rules: SLV-89
// expect: stone: not silver (no answer): prover failed: cbmc timed out after 1 s; the loop at line 40 runs as often as the inputs say
// expect[esbmc]: stone: not silver (no answer): prover failed: esbmc timed out after 1 s; the loop at line 40 runs as often as the inputs say
unsigned gcd(unsigned a, unsigned b) {
  while (b != 0) {
    unsigned t = a % b;
    a = b;
    b = t;
  }
  return a;
}
