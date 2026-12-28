// pork-args: --silver
//
// SLV-125: the do-while form with the condition k != E or E - k > 0, and
// the do-while countdown `T k = E; do { <round> --k; } while (k > 0);`.
// The first round runs whatever E is, so a later round has k < E only
// when K0 < E (E > 0 for the countdown) held at the do: behind a guard
// such as `if (n == 0) return 0;` it does, and the loop is proved for
// every size. Without the guard the first round's error is found, or the
// loop is unrolled.

// std-trust: builtin
#include <cstddef>
#include <span>

namespace guarded {

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int difference(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) r = 1;
    i += 1;
  } while (n - i > 0);
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int difference_signed(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  if (n <= 0) return 0;
  int i = 0;
  do {
    if (s[static_cast<std::size_t>(i)] == 7) r = 1;
    ++i;
  } while (n - i > 0);
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int down(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = n;
  do {
    if (s[i - 1] == 7) r = 1;
    --i;
  } while (i > 0);
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int down_signed(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  if (n <= 0) return 0;
  int i = n;
  do {
    if (s[static_cast<std::size_t>(i - 1)] == 7) r = 1;
    --i;
  } while (i > 0);
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int not_equal_unguarded(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) r = 1;
    ++i;
  } while (i != n);
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int not_equal_past(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i + 1] == 7) r = 1;
    ++i;
  } while (i != n);
  return r;
}

// For n = 0 the loop runs on past n: unrolled.
// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit
int not_equal_counts(std::size_t n) {
  std::size_t i = 0;
  int r = 0;
  do {
    if (i % 2 == 0) r = 1;
    ++i;
  } while (i != n);
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int down_unguarded(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = n;
  do {
    if (s[i - 1] == 7) r = 1;
    --i;
  } while (i > 0);
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int down_past(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = n;
  do {
    if (s[i] == 7) r = 1;
    --i;
  } while (i > 0);
  return r;
}

// n = INT_MIN: n - 1 overflows after the first round.
// rules: SLV-125
// expect: stone: not silver (error): arithmetic overflow on signed -
int difference_unguarded(int n) {
  int r = 0;
  int i = 0;
  do {
    if (i % 2 == 0) r = 1;
    ++i;
  } while (n - i > 0);
  return r;
}

}  // namespace guarded
