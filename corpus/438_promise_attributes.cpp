// STN-184: attributes that promise the compiler something it optimizes on
// (`const`, `pure`, `nonnull`, `returns_nonnull`, `assume_aligned`,
// `alloc_align`, `alloc_size`, `malloc`) are not checked by Stone, so a
// function declared with one is not Stone, and neither is a call to such a
// function in the project. At -O2, `const` on a function that reads through
// a reference lets the compiler reuse the first call's result, and `nonnull`
// drops the null test in the body.

// rules: STN-184
// expect: not-stone: attribute 'const' promises the compiler what Stone does not check
__attribute__((const)) int read_ref(const int& r) { return r; }
// rules: STN-184
// expect: not-stone: calls 'read_ref', declared const
int twice(int& x) {
  const int a = read_ref(x);
  x = 5;
  return a + read_ref(x);
}
// rules: STN-184
// expect: not-stone: attribute 'pure'
[[gnu::pure]] int bump(int& x) {
  x = x + 1;
  return x;
}
// rules: STN-184
// expect: not-stone: attribute 'nonnull'
__attribute__((nonnull)) int deref_or(const int* p) { return p != nullptr ? *p : -1; }
// On a parameter.
// rules: STN-184
// expect: not-stone: attribute 'nonnull'
int deref_param(const int* p __attribute__((nonnull))) { return p != nullptr ? *p : -1; }
// rules: STN-184
// expect: not-stone: attribute 'returns_nonnull'
__attribute__((returns_nonnull)) const int* same(const int* p) { return p; }
// rules: STN-184
// expect: not-stone: attribute 'assume_aligned'
__attribute__((assume_aligned(64))) const int* aligned(const int* p) { return p; }
// On an earlier declaration only.
__attribute__((pure)) int later(int x);
// rules: STN-184
// expect: not-stone: attribute 'pure'
int later(int x) { return x + 1; }
// A declaration pork has no body for, trusted in the trust file: the call
// is still not Stone.
__attribute__((nonnull)) int outside(const int* p);
// rules: STN-184
// expect: not-stone: calls 'outside', declared nonnull
int call_outside() { return outside(nullptr); }

// Attributes that promise nothing about the program stay Stone (STN-182's list).
// rules: STN-184
// expect: stone
[[nodiscard]] __attribute__((always_inline)) inline int plain(int x) { return x + 1; }
