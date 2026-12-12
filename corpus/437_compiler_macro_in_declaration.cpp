// A declaration outside the function whose text uses a macro defined under a
// condition on the compiler is another declaration in another compiler's
// build (STN-131): an array bound, a field's type, a typedef, a constant, an
// enumerator, `constexpr` on a variable, a base. STN-182's attributes are the
// same in every branch, except `constexpr`.

#if defined(__GNUC__) && !defined(OTHER)
#define D_N 8
#define D_T int
#define D_CEXPR constexpr
#define D_EXPORT __attribute__((visibility("default")))
#define D_INLINE inline
#define D_LIKELY(x) __builtin_expect(!!(x), 1)
#else
#define D_N 2
#define D_T const int*
#define D_CEXPR
#define D_EXPORT
#define D_INLINE
#define D_LIKELY(x) (x)
#endif

// An array bound in a field.
struct A { int a[D_N]; };
// rules: STN-131
// expect: not-stone: 'A::a', whose declaration uses macro 'D_N'
int last(const A& x) { return x.a[7]; }

// A field's type: a pointer in the other branch.
struct T { D_T v; };
// rules: STN-131
// expect: not-stone: 'T::v', whose declaration uses macro 'D_T'
int get(const T& t) { return t.v ? 1 : 0; }

// The struct is only named: its fields are part of it all the same.
// rules: STN-131
// expect: not-stone: 'A::a'
int size_of_a() { return static_cast<int>(sizeof(A)); }

// typedef and using.
typedef D_T alias_t;
using alias_u = D_T;
// rules: STN-131
// expect: not-stone: 'alias_t'
int via_alias(alias_t v) { return v ? 1 : 0; }
// rules: STN-131
// expect: not-stone: 'alias_u'
int via_using(alias_u v) { return v ? 1 : 0; }

// A typedef of a struct whose field uses the macro.
typedef A A2;
// rules: STN-131
// expect: not-stone: 'A::a'
int via_typedef_struct(const A2& x) { return x.a[0]; }

// A constant, and one computed from it.
constexpr int k_n = D_N;
constexpr int k_m = k_n + 1;
// rules: STN-131
// expect: not-stone: 'k_n'
int via_const() { int a[8] = {}; return a[k_n - 1]; }
// rules: STN-131
// expect: not-stone: 'k_n'
int via_const2() { int a[9] = {}; return a[k_m - 1]; }

// An enumerator, and the enum as a type.
enum E { e_n = D_N, e_other };
// rules: STN-131
// expect: not-stone: 'e_n'
int via_enum() { int a[8] = {}; return a[e_n - 1]; }
// rules: STN-131
// expect: not-stone: 'E'
int via_enum_type(E e) { return e == e_other ? 1 : 0; }

// `constexpr` in one branch only: a global that can be written otherwise.
D_CEXPR int g_limit = 5;
// rules: STN-131
// expect: not-stone: 'g_limit', whose declaration uses macro 'D_CEXPR'
int via_var(int x) { return x < g_limit ? x : g_limit; }

// A hint is the same only as a whole condition, not in a constant.
constexpr bool k_hint = D_LIKELY(k_n > 0);
// rules: STN-131
// expect: not-stone: 'k_hint'
int via_hint() { return k_hint ? 1 : 0; }

// A base whose field uses the macro.
struct Derived : A { int b; };
// rules: STN-131
// expect: not-stone: 'A::a'
int via_base(const Derived& d) { return d.b; }

// A class template whose field uses the macro.
template <typename U>
struct Box { U u[D_N]; };
// rules: STN-131
// expect: not-stone: 'Box<int>::u'
int via_template(const Box<int>& b) { return b.u[0]; }

// Accepted: attributes only, on a struct and on a variable.
struct D_EXPORT Exported { int a[4]; };
// rules: STN-182
// expect: stone
int exported(const Exported& x) { return x.a[3]; }
D_INLINE constexpr int k_inline = 4;
// rules: STN-182
// expect: stone
int via_inline() { int a[4] = {}; return a[k_inline - 1]; }

// Accepted: what stands before `struct` belongs to the variable declared
// with it, which is constexpr in every branch; the struct is the same.
#if defined(__GNUC__) && !defined(OTHER)
#define D_VARIABLE inline constexpr
#else
#define D_VARIABLE static constexpr
#endif
D_VARIABLE struct Policy { int n[2]; } policy = {};
// rules: STN-131
// expect: stone
int with_policy(const Policy& p) { return p.n[1]; }
// rules: STN-131
// expect: not-stone: 'policy', whose declaration uses macro 'D_VARIABLE'
int via_policy() { return policy.n[1]; }

// Accepted: the macro is in a member function's body, which has a verdict of
// its own; the struct's data is the same.
struct WithMethod {
  int a[4];
  // rules: STN-182
  // expect: stone
  int first() const {
    if (D_LIKELY(a[0] > 0)) return a[0];
    return 0;
  }
};
// rules: STN-131
// expect: stone
int with_method(const WithMethod& w) { return w.a[3]; }

// Control: the same declarations without the macro.
struct B { int a[8]; };
// rules: STN-131
// expect: stone
int last_b(const B& x) { return x.a[7]; }
constexpr int k_b = 8;
// rules: STN-131
// expect: stone
int via_const_b() { int a[8] = {}; return a[k_b - 1]; }
