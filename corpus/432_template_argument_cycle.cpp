// A class whose field is a std template that is not trusted, with a pointer
// back to the class as template argument (STN-51): the reason for the
// argument asks whether the class is an object type while that is being
// worked out. Once this recursed until the stack ran out.

#include <atomic>
#include <optional>
#include <vector>

// To itself.
struct S {
  // rules: STN-51, STN-169
  // expect: not-stone: member of non-object type S (field 'n' of S has type std::atomic<S *>
  int f() const { return 0; }
  std::atomic<S*> n;
};

// rules: STN-51
// expect: not-stone: parameter 's' has type const S & (field 'n' of S has type std::atomic<S *>
int g(const S& s) { return s.f(); }

// Through two classes.
struct B;
struct A {
  // rules: STN-51, STN-169
  // expect: not-stone: member of non-object type A (field 'b' of A has type std::atomic<B *>
  int f() const { return 0; }
  std::atomic<B*> b;
};
struct B {
  // rules: STN-51, STN-169
  // expect: not-stone: member of non-object type B (field 'a' of B has type std::atomic<A *>
  int f() const { return 0; }
  std::atomic<A*> a;
};

// Through another template inside the argument.
struct N {
  // rules: STN-51, STN-169
  // expect: not-stone: member of non-object type N (field 'deep' of N has type std::atomic<std::vector<N *> *>
  int f() const { return 0; }
  std::atomic<std::vector<N*>*> deep;
};

// Through std::vector and std::optional, untrusted here (the corpus runs
// without the built-in std trust). The method does not touch the field
// (STN-179); one that does is rejected.
struct V {
  // rules: STN-51, STN-179
  // expect: stone
  int f() const { return 0; }
  // rules: STN-51
  // expect: not-stone: member of non-object type V (field 'kids' of V has type std::vector<V *>
  bool leaf() const { return kids.empty(); }
  std::vector<V*> kids;
};
struct O {
  // rules: STN-51, STN-179
  // expect: stone
  int f() const { return 0; }
  std::optional<O*> next;
};
