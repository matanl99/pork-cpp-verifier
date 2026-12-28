// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-216: std::advance on a std::array iterator is it += n, checked to
// stay in [begin(), end()].
#include <array>
#include <cassert>
#include <iterator>

// rules: SLV-216
// expect: silver: assuming
int third() {
  std::array<int, 3> a{1, 2, 3};
  auto it = a.begin();
  std::advance(it, 2);
  assert(*it == 3);
  return *it;
}

// rules: SLV-216
// expect: past_end: stone: not silver (error): precondition of 'std::advance': the result is in [begin(), end()]
int past_end() {
  std::array<int, 3> a{1, 2, 3};
  auto it = a.begin();
  std::advance(it, 5);
  return it == a.end() ? 0 : 1;
}

// rules: SLV-216
// expect: unchecked_step: stone: not silver (error): precondition of 'std::advance': the result is in [begin(), end()]
int unchecked_step(int n) {
  std::array<int, 3> a{1, 2, 3};
  auto it = a.begin();
  std::advance(it, n);
  return it == a.end() ? 0 : 1;
}

// rules: SLV-216
// expect: silver: assuming
int checked_step(int n) {
  std::array<int, 3> a{1, 2, 3};
  if (n < 0 || n > 2) return 0;
  auto it = a.begin();
  std::advance(it, n);
  return *it;
}

// rules: SLV-216
// expect: silver: assuming
int unsigned_step(unsigned n) {
  std::array<int, 3> a{1, 2, 3};
  if (n > 3) return 0;
  auto it = a.begin();
  std::advance(it, n);
  return it == a.end() ? 0 : *it;
}
