// What stands before a function's declaration belongs to it (STN-131):
// attributes and an empty macro come before the declaration's range, a
// declaration in a header may carry attributes the definition has, and an
// attribute in a branch not taken is code another compiler sees. A group
// of directives only (configuration) before a function is not.

#if defined(__GNUC__)
#define M_SKIPPED_BAD
#define M_PURE __attribute__((pure))
#define M_NODISCARD [[nodiscard]]
#else
#define M_SKIPPED_BAD __attribute__((nonnull))
#define M_PURE
#define M_NODISCARD [[gnu::pure]]
#endif

int g;

// An empty macro whose branch not taken has nonnull.
// rules: STN-131
// expect: not-stone: uses macro 'M_SKIPPED_BAD', defined under a condition on __GNUC__
M_SKIPPED_BAD int first(const int& x) { return x; }

// pure on an earlier declaration holds for the definition.
M_PURE int bump(int& x);
// rules: STN-131
// expect: not-stone: uses macro 'M_PURE', defined under a condition on __GNUC__
int bump(int& x) { return ++x; }

// A C++ attribute before the declaration.
// rules: STN-131
// expect: not-stone: uses macro 'M_NODISCARD', defined under a condition on __GNUC__
M_NODISCARD int nd(int x) { return x; }

// An attribute that changes no meaning, in a group (STN-182's list).
#if __has_cpp_attribute(nodiscard)
[[nodiscard]]
#endif
// rules: STN-131, STN-182
// expect: stone
int attr_in_group(int x) { return x; }

// pure in the branch taken.
#if defined(__GNUC__)
[[gnu::pure]]
#endif
// rules: STN-131
// expect: not-stone: is written before it in code under a condition on __GNUC__
int pure_in_group(int& x) { return ++x; }

// A whole declaration in the branch not taken, with a nested group in its
// body, is not part of the function after it.
#if defined(_MSC_VER)
inline int other(int x) {
#if defined(_DEBUG)
  return x +
#endif
         1;
}
#endif
// rules: STN-131
// expect: stone
int after_other(int x) { return x; }

#if defined(__GNUC__)
#else
[[gnu::pure]]
#endif
// rules: STN-131
// expect: not-stone: is written before it in code under a condition on __GNUC__
int skipped_attr(int& x) { return ++x; }

namespace n {
// rules: STN-131
// expect: not-stone: uses macro 'M_SKIPPED_BAD'
M_SKIPPED_BAD int in_ns(int x) { return x; }
// rules: STN-131
// expect: stone
int after(int x) { return x; }
}  // namespace n

struct S {
  M_PURE int m(int& x);
  // rules: STN-131
  // expect: stone
  int ok(int x) const { return x; }
};
// rules: STN-131
// expect: not-stone: uses macro 'M_PURE'
int S::m(int& x) { return ++x; }

// rules: STN-131
// expect: not-stone: uses macro 'M_SKIPPED_BAD'
template <typename T> M_SKIPPED_BAD T tmpl(T x) { return x; }
// rules: STN-131
// expect: not-stone: calls non-stone 'tmpl<int>'
int use_tmpl() { return tmpl(3); }

// --- accepted: configuration before a function ---------------------------------

#ifdef __GNUC__
#define CFG_A 1
#pragma GCC diagnostic push
#endif
// rules: STN-131
// expect: stone
int after_config(int x) { return x; }

#if defined(__clang__) && \
    defined(__GNUC__)
#define CFG_B 2  /* a comment */
#endif
// rules: STN-131
// expect: stone
int after_config2(int x) { return x; }
