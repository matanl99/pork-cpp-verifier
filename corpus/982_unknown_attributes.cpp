// STN-251: an attribute or pragma that Stone does not know makes the
// function not Stone. The known ones are listed in summaries/attributes.txt;
// each has no effect on what the code computes, or a rule of its own checks
// it. An attribute the compiler ignores counts too: another compiler may
// act on it. Attributes and pragmas in system headers do not count.

// Known attributes: warnings, inlining, keywords.
struct alignas(8) Box {
  [[no_unique_address]] int x;
};
struct Base {
  // rules: STN-251
  // expect: stone
  virtual ~Base() = default;
  // rules: STN-251
  // expect: stone
  virtual int get() const { return 1; }
};
struct Leaf final : Base {
  // rules: STN-251
  // expect: stone
  int get() const override { return 2; }
};
// rules: STN-251
// expect: stone
[[nodiscard]] __attribute__((cold)) int known([[maybe_unused]] int a, const Box& b) {
  int r = 0;
  switch (a) {
    case 1:
      r = 2;
      [[fallthrough]];
    default:
      r = r + 1;
  }
  if (a > b.x) [[likely]]
    return r;
  return 0;
}
// rules: STN-251
// expect: stone
[[gnu::noinline, deprecated("use known")]] int old_known(int a) { return a; }

// Only for warnings or the thread safety analysis.
struct [[gnu::warn_unused]] Counted {
  int n;
};
class __attribute__((lockable)) Lock {};
// rules: STN-251
// expect: stone
int counted(const Counted& c, const Lock&) { return c.n; }

// On a statement: STN-13 already rejects a statement attribute it does not
// know (`assume` is known: STN-221 checks it).
// rules: STN-251
// expect: stone
int step(int a) { return a + 1; }
// rules: STN-13, STN-251
// expect: not-stone: unsupported statement: AttributedStmt
int unmerged(int a) {
  [[clang::nomerge]] a = step(a);
  return a;
}

// On the function.
// rules: STN-251
// expect: not-stone: attribute 'gnu::flatten' on the function 'flat'
__attribute__((flatten)) int flat(int a) { return a; }

// On a parameter.
// rules: STN-251
// expect: not-stone: attribute 'clang::lifetimebound' on the parameter 'r'
const int& pass(const int& r [[clang::lifetimebound]]) { return r; }

// On a type the function uses: trivial_abi changes how it is passed.
struct [[clang::trivial_abi]] Handle {
  int v;
};
// rules: STN-251
// expect: not-stone: attribute 'clang::trivial_abi' on the type 'Handle'
int value_of(Handle h) { return h.v; }

// On an enum.
enum class [[clang::flag_enum]] Flags { a = 1, b = 2 };
// rules: STN-251
// expect: not-stone: attribute 'clang::flag_enum' on the enum 'Flags'
int bits(Flags f) { return static_cast<int>(f); }

// On a field: `mode` changes its width.
struct Narrow {
  int y __attribute__((mode(QI)));
};
// rules: STN-251
// expect: not-stone: attribute 'gnu::mode' on the field 'y'
int narrow(const Narrow& n) { return n.y; }

// On an alias.
typedef int Loose __attribute__((may_alias));
// rules: STN-251
// expect: not-stone: attribute 'gnu::may_alias' on the alias 'Loose'
int loose(int x) {
  Loose y = x;
  return y;
}

// On a local variable.
// rules: STN-251
// expect: not-stone: attribute 'clang::uninitialized' on the variable 'u'
int local(int x) {
  [[clang::uninitialized]] int u = x;
  return u;
}

// On a lambda in the function.
// rules: STN-251
// expect: not-stone: attribute 'gnu::flatten' on the lambda
int in_lambda(int x) {
  auto f = [](int y) __attribute__((flatten)) { return y; };
  return f(x);
}

// An attribute the compiler does not know: GCC's noipa keeps a call from
// being optimized across, and clang ignores it. Only this function.
// rules: STN-251
// expect: not-stone: that the compiler ignores
__attribute__((noipa)) int ignored(int x) { return x; }
// rules: STN-251
// expect: stone
int after_ignored(int x) { return x + 1; }

// Pragmas that only steer the diagnostics are known.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused"
// rules: STN-251
// expect: stone
int quiet(int x) { return x; }
#pragma GCC diagnostic pop

// Also one that a macro builds with the operator.
#define PRAGMA_IMPL(x) _Pragma(#x)
#define PRAGMA_CLANG(x) PRAGMA_IMPL(clang x)
PRAGMA_CLANG(diagnostic push)
PRAGMA_CLANG(diagnostic ignored "-Wweak-vtables")
// rules: STN-251
// expect: stone
int quiet_macro(int x) { return x; }
PRAGMA_CLANG(diagnostic pop)

// A floating-point mode is known: STN-47 keeps the function out of Silver.
#pragma STDC FP_CONTRACT ON
// rules: STN-251
// expect: stone
int before(int x) { return x; }

// GCC's optimize pragma may turn on -ffast-math for what follows: every
// function after it in the unit. Also through the operator.
_Pragma("GCC optimize(\"fast-math\")")
// rules: STN-251
// expect: not-stone: #pragma GCC optimize at
double scaled(double a, double b) { return a * b; }
