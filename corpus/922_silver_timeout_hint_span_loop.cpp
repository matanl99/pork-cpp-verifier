// pork-args: --silver --silver-timeout=1 --silver-eva=false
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
// expect: silver: assuming std::span size <= 16
void paint(std::span<int> part) {
  for (int& x : part) x = 1;
}

// rules: SLV-89
// expect: stone: not silver (no answer): prover failed: cbmc timed out after 1 s (raise --silver-timeout)
int split(unsigned k) {
  if (k > 16) return -1;
  std::array<int, 16> a{};
  std::span<int> s(a);
  paint(s.first(k));
  paint(s.subspan(k));
  int n = std::accumulate(a.begin(), a.end(), 0);
  assert(n == 16);
  return n;
}

// A loop over integers runs as often as the inputs say: the reason still
// points to a precondition.
// rules: SLV-89
// expect: stone: not silver (no answer): prover failed: cbmc timed out after 1 s; the loop at line 37 runs as often as the inputs say
unsigned gcd(unsigned a, unsigned b) {
  while (b != 0) {
    unsigned t = a % b;
    a = b;
    b = t;
  }
  return a;
}
