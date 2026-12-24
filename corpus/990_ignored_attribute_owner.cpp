// STN-251: an attribute the compiler ignores belongs to the declaration that
// holds it, or to the one it follows or precedes, and rejects the functions
// that use that declaration. A type named only in sizeof or alignof is a
// type the function uses.

// rules: STN-251
// expect: not-stone: that the compiler ignores
int redeclared(int x) { return x + 1; }
// rules: STN-251
// expect: not-stone: calls non-stone 'redeclared'
int caller(int x) { return redeclared(x); }
// After the definition: clang ignores it, another compiler may follow it.
[[gnu::weak]] int redeclared(int x);
// rules: STN-251
// expect: stone
int after_weak(int x) { return x; }

// rules: STN-251
// expect: not-stone: that the compiler ignores
int trailing(int x) { return x + 1; }
int trailing(int x) [[made_up]];
// rules: STN-251
// expect: stone
int after_trailing(int x) { return x; }

enum Mode { first [[gnu::unavailable]], second };
// rules: STN-251
// expect: not-stone: that the compiler ignores on 'first'
int use_first(int x) { return x + first; }
// rules: STN-251
// expect: stone
int use_second(int x) { return x + second; }

template <class T>
struct [[made_up]] Holder {
  T v;
};
// rules: STN-251
// expect: not-stone: that the compiler ignores on 'Holder'
int use_holder(int x) {
  Holder<int> h{x};
  return h.v;
}

typedef int wide_t __attribute__((mode(DI)));
typedef int vec_t __attribute__((vector_size(16)));
struct __attribute__((may_alias)) Alias {
  int v;
};
// rules: STN-251
// expect: not-stone: attribute 'gnu::vector_size' on a type
int align_of_vector(int x) { return x + static_cast<int>(alignof(vec_t)); }
// rules: STN-251
// expect: not-stone: attribute 'gnu::mode' on the alias 'wide_t'
int size_of_mode(int x) { return x + static_cast<int>(sizeof(wide_t)); }
// rules: STN-251
// expect: not-stone: attribute 'gnu::may_alias' on the type 'Alias'
int size_of_may_alias(int x) { return x + static_cast<int>(sizeof(Alias)); }
// rules: STN-251
// expect: stone
int size_of_int(int x) { return x + static_cast<int>(sizeof(int)); }
