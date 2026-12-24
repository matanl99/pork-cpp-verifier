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

// An attribute on a local declaration of another function is that
// function's too.
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int locally_marked(int x) { return x * 2; }
// rules: STN-251
// expect: not-stone: calls non-stone 'locally_marked'
int use_locally_marked(int x) { return locally_marked(x); }
// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int marks_locally(int x) {
  [[gnu::noipa]] int locally_marked(int);
  return x;
}
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int marked_after(int x) { return x - 1; }
struct Marker {
  // rules: STN-251
  // expect: not-stone: unsupported local declaration: Function
  int mark(int x) const {
    {
      int marked_after(int) [[gnu::noipa]];
    }
    return x;
  }
};
// A plain local declaration says nothing.
// rules: STN-251
// expect: stone
int plain_local(int x) { return x + 3; }
// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int declares_plain(int x) {
  [[gnu::noipa]] int y = x;
  int plain_local(int);
  return y + plain_local(x);
}

// An attribute written first belongs to every declarator of the
// declaration; one after a declarator to that one.
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int group_first(int x) { return x + 4; }
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int group_second(int x) { return x + 5; }
// rules: STN-251
// expect: stone
int group_plain(int x) { return x + 6; }
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int group_last(int x) { return x + 7; }
// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int declares_groups(int x) {
  [[gnu::noipa]] int group_first(int), group_second(int);
  int group_plain(int), group_last(int) [[gnu::noipa]];
  return x;
}

[[gnu::noipa]] int file_first(int), file_second(int);
// rules: STN-251
// expect: not-stone: that the compiler ignores
int file_first(int x) { return x + 1; }
// rules: STN-251
// expect: not-stone: that the compiler ignores
int file_second(int x) { return x + 2; }

constexpr int plain_value = 1, marked_value [[gnu::noipa]] = 2;
// rules: STN-251
// expect: stone
int use_plain_value(int x) { return x + plain_value; }
// rules: STN-251
// expect: not-stone: that the compiler ignores on 'marked_value'
int use_marked_value(int x) { return x + marked_value; }

// A comment between the attribute and the declaration is no separator.
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int commented(int x) { return x + 8; }
// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int declares_commented(int x) {
  [[gnu::noipa]] /* see the definition; it is above */ int commented(int);
  return x;
}

// A macro use: every declaration it writes.
#define PORK_CASE_GROUP [[gnu::noipa]] int in_macro_a(int), in_macro_b(int), in_macro_c(int)
// rules: STN-251
// expect: not-stone: on a local declaration of it that the compiler ignores
int in_macro_b(int x) { return x + 9; }
// rules: STN-251
// expect: not-stone: unsupported local declaration: Function
int declares_in_macro(int x) {
  PORK_CASE_GROUP;
  return x;
}

// After the name of the middle declarator: that one only.
// rules: STN-251
// expect: stone
int middle_a(int x) { return x + 1; }
// rules: STN-251
// expect: not-stone: that the compiler ignores
int middle_b(int x) { return x + 2; }
// rules: STN-251
// expect: stone
int middle_c(int x) { return x + 3; }
int middle_a(int), middle_b [[gnu::noipa]] (int), middle_c(int);

// After a macro use that writes several declarators: which one it follows
// is not known at the use, so each of them.
#define PORK_CASE_TWO(a, b) int a(int), b(int)
// rules: STN-251
// expect: not-stone: that the compiler ignores
int after_macro_a(int x) { return x + 1; }
// rules: STN-251
// expect: not-stone: that the compiler ignores
int after_macro_b(int x) { return x + 2; }
PORK_CASE_TWO(after_macro_a, after_macro_b) [[gnu::noipa]];
