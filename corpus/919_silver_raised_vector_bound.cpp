// pork-args: --silver --vector-bound=64
//
// SLV-81: a loop over a container or a span ends within the model's sizes,
// --vector-bound + --vector-growth rounds at most. Its counter's limit is that
// size + 1 also when it is above --unwind, so a raised --vector-bound is
// proved without raising --unwind.

// std-trust: builtin
#include <span>
#include <vector>

// rules: SLV-81
// expect: silver: assuming std::vector size <= 64
int wrap_sum(const std::vector<int>& v) {
  int s = 0;
  for (int x : v) s = (s + x % 1024) % 1024;
  return s;
}

// The same through a span.
// rules: SLV-81
// expect: silver: assuming std::span size <= 64
int wrap_sum_part(std::span<const int> part) {
  int s = 0;
  for (const int& x : part) s = (s + x % 1024) % 1024;
  return s;
}

// A write loop is proved for any size, so the raised bound is not needed.
// rules: SLV-81
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void paint(std::span<int> part) {
  for (int& x : part) x = 1;
}

// A run-time error that needs more than 40 elements is still found.
// rules: SLV-81
// expect: stone: not silver: division by zero
int many_positive(const std::vector<int>& v) {
  int n = 0;
  for (int x : v) n = n + (x > 0 ? 1 : 0);
  int z = n > 40 ? 0 : 1;
  return 100 / z;
}

// The same through a span.
// rules: SLV-81
// expect: stone: not silver: division by zero
int many_set(std::span<const int> part) {
  int n = 0;
  for (const int& x : part) n = n + (x > 0 ? 1 : 0);
  int z = n > 40 ? 0 : 1;
  return 100 / z;
}

// A loop whose bound is not a size keeps --unwind.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind)
int count_down(unsigned n) {
  int k = 0;
  while (n > 0) {
    --n;
    k = 1;
  }
  return k;
}
