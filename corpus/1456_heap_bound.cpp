// SLV-258, SLV-261: the heap line of Silver verdicts with --heap. A function
// that allocates nothing (STN-270) has 0 without a proof of its own; the
// model of SLV-259 counts no allocation yet, so any other bound is unknown
// and names the first allocation.
// pork-args: --silver --heap
// std-trust: builtin
#include <pork/annotations.hpp>
#include <span>
#include <vector>

// rules: SLV-258, SLV-261
// expect-heap: heap <= 0 bytes (requested)
// expect: silver: assuming
int sum(std::span<const int> s) {
  int t = 0;
  for (int x : s) t += x % 100;
  return t;
}

// rules: SLV-258, SLV-261
// expect-heap: heap unknown (std::vector::push_back at
// expect: silver: assuming
std::size_t grow(std::vector<int>& v) {
  v.push_back(1);
  return v.size();
}

// Below Silver: no heap line.
// rules: SLV-261
// expect: stone: not silver
int divide(int a, int b) {
  return a / b;
}
