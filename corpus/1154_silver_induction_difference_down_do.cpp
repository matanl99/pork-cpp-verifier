// pork-args: --silver
//
// SLV-125: a loop whose round is statements is proved by induction also
// with the condition E - k > 0 (k from 0 by 1), as the loop down
// `for (T k = E; k > 0; --k)` (also as a while loop), and as the do-while
// form `T k = K0; do { <round> <step of k>; } while (k < E);` (or
// k + C <= E, and k != E behind a guard as in 1142). The proof is not
// bound by the number of rounds. E - k > 0 from another start or by
// another step, and a do-while with a continue, keep the old proof,
// bounded by the unrolling.

// std-trust: builtin
#include <cstddef>
#include <span>

namespace spellings {

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int difference_read(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = 0; n - i > 0; ++i) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// A negative n: n - 0 is n and the loop does not run.
// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int difference_while(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  int i = 0;
  while (n - i > 0) {
    if (s[static_cast<std::size_t>(i)] == 7) r = 1;
    ++i;
  }
  return r;
}

// rules: SLV-125
// expect: silver
int difference_param(int n) {
  int r = 0;
  for (int i = 0; n - i > 0; ++i) {
    r = i;
  }
  return r;
}

// From 1, n - 1 wraps for an empty span: the loop runs off it.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int difference_from_one(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = 1; n - i > 0; ++i) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int difference_by_two(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = 0; n - i > 0; i += 2) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int down_read(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = n; i > 0; --i) {
    if (s[i - 1] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: silver
int down_divide(int n) {
  int r = 0;
  for (int i = n; i > 0; i--) {
    r = 100 / i;
  }
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int down_past(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = n; i > 0; --i) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int down_while(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  int i = n;
  while (i > 0) {
    if (s[static_cast<std::size_t>(i - 1)] == 7) r = 1;
    --i;
  }
  return r + i;
}

// i is 0 after the loop.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int down_while_after(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = n;
  while (i > 0) {
    if (s[i - 1] == 7) r = 1;
    --i;
  }
  return r + s[i];
}

// rules: SLV-125
// expect: stone: not silver (error): division by zero
int down_to_zero(int n) {
  int r = 0;
  for (int i = n; i > 0; --i) {
    r = 100 / (i - 1);
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int do_read(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) r = 1;
    ++i;
  } while (i < n);
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int do_signed(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  if (n <= 0) return 0;
  int i = 0;
  do {
    if (s[static_cast<std::size_t>(i)] == 7) r = 1;
    ++i;
  } while (i < n);
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int do_plus_le_by_two(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) r = 1;
    i += 2;
  } while (i + 1 <= n);
  return r;
}

// The first round runs on an empty span too.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int do_unguarded(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) r = 1;
    ++i;
  } while (i < n);
  return r;
}

// Without a break i ends at n.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int do_break(std::span<const int> s) {
  const std::size_t n = s.size();
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) break;
    ++i;
  } while (i < n);
  return s[i];
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int do_not_equal(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) r = 1;
    ++i;
  } while (i != n);
  return r;
}

// A continue skips the step of k: the loop is unrolled.
// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit
int do_continue(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  if (n == 0) return 0;
  std::size_t i = 0;
  do {
    if (s[i] == 7) {
      r = 1;
      continue;
    }
    ++i;
  } while (i < n);
  return r;
}

}  // namespace spellings
