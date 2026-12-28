// pork-args: --silver
//
// SLV-125: a loop whose round is statements is proved by induction in
// three more spellings of the counted for loop: the same loop as a while
// loop with the step of k as the last statement of the body, the
// condition k != E with a std::size_t k from 0 by 1, and k < E with k and
// E of one signed type, K0 a constant of at least 0 and the step 1. The
// proof is not bound by the number of rounds. A while loop with a
// continue, k != E from another start or by another step, and a signed
// counter with k + 1 <= E or k != E keep the old proof, bounded by the
// unrolling.

// std-trust: builtin
#include <cstddef>
#include <span>

namespace spellings {

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int while_read(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  while (i < n) {
    if (s[i] == 7) r = 1;
    ++i;
  }
  return r;
}

// k keeps its last value after the while loop: n.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int while_after(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  while (i < n) {
    if (s[i] == 7) r = 1;
    ++i;
  }
  return r + s[i];
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int while_past(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  while (i < n) {
    if (s[i + 1] == 7) r = 1;
    ++i;
  }
  return r;
}

// A continue skips the step of k: the loop is unrolled.
// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit
int while_continue(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  while (i < n) {
    if (s[i] == 7) {
      r = 1;
      continue;
    }
    ++i;
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int ne_read(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = 0; i != n; ++i) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int ne_while(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  std::size_t i = 0;
  while (i != n) {
    if (s[i] == 7) r = 1;
    ++i;
  }
  return r;
}

// From 1 an empty span is never reached: the loop runs off it.
// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int ne_from_one(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = 1; i != n; ++i) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int ne_by_two(std::span<const int> s) {
  const std::size_t n = s.size();
  int r = 0;
  for (std::size_t i = 0; i != n; i += 2) {
    if (s[i] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
int int_read(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  for (int i = 0; i < n; ++i) {
    if (s[static_cast<std::size_t>(i)] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
long long_from_two(std::span<const int> s) {
  const long n = static_cast<long>(s.size());
  long r = 0;
  for (long i = 2; i < n; ++i) {
    if (s[static_cast<std::size_t>(i - 2)] == 7) r = 1;
  }
  return r;
}

// rules: SLV-125
// expect: stone: not silver (error): precondition of 'std::span::operator[]': index < size()
int int_below(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  for (int i = 0; i < n; ++i) {
    if (s[static_cast<std::size_t>(i - 1)] == 7) r = 1;
  }
  return r;
}

// i + 1 overflows for n = INT_MAX: only up to the bound.
// rules: SLV-125
// expect: silver: assuming std::span size <= 16
int int_le(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  for (int i = 0; i + 1 <= n; ++i) {
    if (s[static_cast<std::size_t>(i)] == 7) r = 1;
  }
  return r;
}

// A negative n is never reached: only up to the bound.
// rules: SLV-125
// expect: silver: assuming std::span size <= 16
int int_ne(std::span<const int> s) {
  const int n = static_cast<int>(s.size());
  int r = 0;
  for (int i = 0; i != n; ++i) {
    if (s[static_cast<std::size_t>(i)] == 7) r = 1;
  }
  return r;
}

}  // namespace spellings
