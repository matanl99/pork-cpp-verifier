// En funktionspekare väljer inte överlagringsrad i summaries/std.txt
// (granskning av Classify/std 2026-12-04, C8). LocalCheck avvisar i dag
// funktionspekaruttryck; lånemodellens dom ska ändå vara rätt.
#include <algorithm>
#include <vector>

// rules: STN-77
// expect: stone
int add(int a, int b) { return a + b; }
// rules: STN-77
// expect: stone
int inc(int a) { return a + 1; }

// Binär transform: (b.begin(), b.begin() + 1) är inget intervall.
// rules: STN-77
// expect: not-stone
// loans: rejected: iterator arguments 3 and 4 of 'std::transform' may point into the same object
void binary(std::vector<int>& a, std::vector<int>& b) {
  std::transform(a.begin(), a.end(), b.begin(), b.begin() + 1, add);
}
// Unary transform in place: as with a lambda (STN-79, a function name).
// rules: STN-77, STN-79
// expect: stone: assuming std::transform
// loans: ok
void unary(std::vector<int>& a) { std::transform(a.begin(), a.end(), a.begin(), inc); }
