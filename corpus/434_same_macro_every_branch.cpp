// Macros defined under a condition on the compiler (STN-131) whose every
// definition, the branches not taken included, gives the same program
// (STN-182): attributes that change no meaning, `inline`, `constexpr`, and
// hints about a condition. Everything else still rejects.

#include <type_traits>

#if defined(__GNUC__)
#define M_INLINE inline __attribute__((always_inline, visibility("default")))
#define M_GNU_INLINE [[gnu::always_inline]] inline
#define M_CONSTEXPR constexpr
#define M_NODISCARD [[nodiscard]] [[deprecated("old")]]
#define M_LIKELY(x) __builtin_expect(!!(x), 1)
#define M_UNLIKELY(x) \
  __builtin_expect(static_cast<bool>(x), 0)
#define M_WIDTH 64
#define M_PURE __attribute__((pure))
#define M_NORETURN [[noreturn]]
#define M_RAW_EXPECT(x) __builtin_expect((x), 1)
#define M_MIXED inline
#define M_FALLBACK inline
#define M_SKIPPED_BAD
#define M_CONSTEXPR_ASK constexpr
#define M_BARE(x) __builtin_expect(!!(x), 1)
#else
#define M_INLINE inline
#define M_GNU_INLINE inline
#define M_CONSTEXPR
#define M_NODISCARD
#define M_LIKELY(x) (x)
#define M_UNLIKELY(x) !!(x)
#define M_WIDTH 32
#define M_PURE
#define M_NORETURN
#define M_RAW_EXPECT(x) (x)
#define M_MIXED(x) (x)
#define M_SKIPPED_BAD __attribute__((nonnull))
#define M_CONSTEXPR_ASK
#define M_BARE(x) x
#endif
// Another compiler gets the fallback.
#ifndef M_FALLBACK
#define M_FALLBACK static
#endif

// --- accepted -----------------------------------------------------------------

// rules: STN-182
// expect: stone
M_INLINE int twice(int x) { return 2 * x; }
// rules: STN-182
// expect: stone
M_GNU_INLINE int thrice(int x) { return 3 * x; }
// rules: STN-182
// expect: stone
M_CONSTEXPR int square(int x) { return x * x; }
// rules: STN-182
// expect: stone
M_NODISCARD int half(int x) { return x / 2; }

// rules: STN-182
// expect: stone
int clamp_pos(int x) {
  if (M_LIKELY(x > 0)) return x;
  return 0;
}
// rules: STN-182
// expect: stone
int count_down(int n) {
  int steps = 0;
  while (M_LIKELY(n > 0) && !M_UNLIKELY(n == 7)) {
    --n;
    ++steps;
  }
  return steps;
}
// rules: STN-182
// expect: stone
int pick(int a, int b) { return M_UNLIKELY(a < b) ? a : b; }

// __builtin_expect written directly gives its first argument.
// rules: STN-182
// expect: stone
int direct(int x) { return __builtin_expect(x, 0) + 1; }

// --- rejected -----------------------------------------------------------------

// Different values.
// rules: STN-131
// expect: not-stone: uses macro 'M_WIDTH', defined under a condition on __GNUC__
int width() { return M_WIDTH; }

// pure promises no side effects.
// rules: STN-131
// expect: not-stone: uses macro 'M_PURE', defined under a condition on __GNUC__
M_PURE int bump(int& x) { return ++x; }

// noreturn in one branch.
// rules: STN-131
// expect: not-stone
M_NORETURN void stop(int& x) { x = 0; }

// The branch not taken has an attribute outside the list.
// rules: STN-131
// expect: not-stone: uses macro 'M_SKIPPED_BAD', defined under a condition on __GNUC__
M_SKIPPED_BAD int first(const int& x) { return x; }

// __builtin_expect of x not converted to bool: for 0.5 it gives 0, and
// `if (0.5)` is true.
// rules: STN-131
// expect: not-stone: uses macro 'M_RAW_EXPECT', defined under a condition on __GNUC__
int raw(double d) { return M_RAW_EXPECT(d) ? 1 : 0; }

// A hint whose parameter is not in parentheses in one branch: there
// `M_BARE(a || b) && c` is `a || (b && c)`, another condition.
// rules: STN-182
// expect: not-stone: uses macro 'M_BARE', defined under a condition on __GNUC__
int bare(bool a, bool b, bool c) {
  if (M_BARE(a || b) && c) return 1;
  return 0;
}

// A hint whose value is used, not as a condition.
// rules: STN-131
// expect: not-stone: uses macro 'M_LIKELY', defined under a condition on __GNUC__
int as_value(int x) { return M_LIKELY(x) + 1; }
// rules: STN-131
// expect: not-stone: uses macro 'M_LIKELY', defined under a condition on __GNUC__
int compared(int x) {
  if (M_LIKELY(x) == 1) return 1;
  return 0;
}

// Attributes in one branch, a hint in the other.
// rules: STN-131
// expect: not-stone: uses macro 'M_MIXED', defined under a condition on __GNUC__
M_MIXED int mixed(int x) { return x; }

// A fallback definition for another compiler.
// rules: STN-131
// expect: not-stone: uses macro 'M_FALLBACK', defined under a condition on __GNUC__
M_FALLBACK int fallback(int x) { return x; }

// A later definition outside every group is the same in every build.
#undef M_INLINE
#define M_INLINE static
// rules: STN-182
// expect: stone
M_INLINE int later(int x) { return x; }

// constexpr in one branch, and the function asks whether it is constant-evaluated.
// rules: STN-131
// expect: not-stone: uses macro 'M_CONSTEXPR_ASK', defined under a condition on __GNUC__
M_CONSTEXPR_ASK int ask(int x) { return std::is_constant_evaluated() ? x : -x; }

// rules: STN-131
// expect: not-stone: uses macro 'M_CONSTEXPR', defined under a condition on __GNUC__
M_CONSTEXPR int consteval_branch(int x) {
  if consteval {
    return x;
  } else {
    return -x;
  }
}

// ...or a function of the program it calls asks.
// rules: STN-131
// expect: stone: assuming std::is_constant_evaluated
constexpr int helper(int x) { return std::is_constant_evaluated() ? x : x + 1; }
// rules: STN-131
// expect: not-stone: uses macro 'M_CONSTEXPR', defined under a condition on __GNUC__
M_CONSTEXPR int calls_helper(int x) { return helper(x); }
