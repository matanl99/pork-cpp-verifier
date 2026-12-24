// Functions outside the first standalone domain: calls, side effects,
// several statements, other types, pointers, objects and other forms of
// declaration. Standalone Silver has to turn every one of them down
// (`no-standalone`), safe or not. Where a call is given the function is also
// undefined for it, so no mode may give it Silver. The two helpers that are
// only called are themselves plain expressions and keep the tags of the
// first domain.

// ---- Calls ---------------------------------------------------------------

// silver -- being called does not change the function itself: the divisor is in 1..15
int helper_inverse(int y) { return 100 / (y % 8 + 8); }

// never-silver: helper_unsafe(0) -- division by zero
int helper_unsafe(int y) { return 100 / y; }

// no-standalone -- calls a helper
int calls_safe(int x) { return helper_inverse(x); }

// no-standalone: calls_unsafe(0) -- the callee divides by its argument
int calls_unsafe(int x) { return helper_unsafe(x); }

// no-standalone: calls_twice(1) -- the inner call returns 100 / 9 = 11, and 11 - 11 = 0 is the next divisor
int calls_twice(int x) { return helper_unsafe(helper_inverse(x) - 11); }

// ---- Side effects and globals -----------------------------------------------

int g_store = 0;
int g_div = 1;
const int k_zero = 0;
static const int k_two = 2;

// no-standalone -- writes a global
int stores(int x) { return g_store = x / 2; }

// no-standalone: pre_incr(INT_MAX) -- ++x overflows
int pre_incr(int x) { return ++x; }

// no-standalone: post_incr(INT_MAX) -- x++ overflows although the old value is returned
int post_incr(int x) { return x++; }

// no-standalone: comma(5) -- the parameter is set to 0 before the division
int comma(int x) { return (x = 0, 1 / x); }

// no-standalone: (g_div = 0, reads_global(1)) -- the divisor is a global, not a parameter
int reads_global(int x) { return x / g_div; }

// no-standalone: const_global(1) -- the constant is 0
int const_global(int x) { return x / k_zero; }

// no-standalone -- reads a global constant
int const_two(int x) { return x / k_two; }

// no-standalone: volatile_div(0) -- a volatile parameter
int volatile_div(volatile int x) { return 1 / x; }

// ---- Statements --------------------------------------------------------------

// no-standalone -- a local variable
int local(int x) {
  int h = x / 2;
  return h;
}

// no-standalone: guard_stmt(INT_MIN, -1) -- the guard removes 0 but not INT_MIN / -1
int guard_stmt(int x, int y) {
  if (y == 0) return 0;
  return x / y;
}

// no-standalone -- a branch; the division runs only for y >= 1
int guard_positive(int x, int y) {
  if (y <= 0) return 0;
  return x / y;
}

// no-standalone: loop_sum(65537) -- 0 + 1 + ... + 65536 = 2147516416 > INT_MAX
int loop_sum(int n) {
  int s = 0;
  for (int i = 0; i < n; ++i) s += i;
  return s;
}

// ---- Types ---------------------------------------------------------------------

enum Level : int { Low, High };

// no-standalone: uquot(1u, 0u) -- unsigned division by zero
unsigned uquot(unsigned x, unsigned y) { return x / y; }

// no-standalone -- unsigned addition wraps
unsigned uadd(unsigned x, unsigned y) { return x + y; }

// no-standalone: ladd(LONG_MAX) -- 64-bit overflow
long ladd(long x) { return x + 1; }

// no-standalone -- 64-bit: INT_MAX + 1 fits in long
long widened(int x) { return x + 1L; }

// no-standalone: mixed_wide(1, 0L) -- division by zero in long
int mixed_wide(int x, long y) { return x / y; }

// no-standalone -- unsigned arithmetic, then a modular conversion to int
int mixed_unsigned(int x, unsigned y) { return x + y; }

// no-standalone: mixed_unsigned_div(1, UINT_MAX) -- y + 1 wraps to 0
int mixed_unsigned_div(int x, unsigned y) { return x / (y + 1); }

// no-standalone -- both operands are promoted to int, |product| <= 2^30
int short_prod(short a, short b) { return a * b; }

// no-standalone: short_div(-32768) -- promoted to int, -32768 + 32768 = 0
int short_div(short s) { return 100 / (s + 32768); }

// no-standalone: char_div('\0') -- division by zero
int char_div(char c) { return 100 / c; }

// no-standalone: bool_div(false) -- division by zero
int bool_div(bool b) { return 1 / b; }

// no-standalone: from_double(1.0e10) -- the value does not fit in int
int from_double(double d) { return d; }

// no-standalone: enum_div(Low) -- Low is 0
int enum_div(Level l) { return 10 / l; }

// no-standalone [bitint_succ]: bitint_succ(2147483647) -- a 32-bit _BitInt overflows like int
_BitInt(32) bitint_succ(_BitInt(32) x) { return x + 1; }

// ---- Pointers and objects ---------------------------------------------------------

struct Pair {
  int a, b;
  // no-standalone [Pair::quot]: Pair{1, 0}.quot() -- a method dividing by a field
  int quot() const { return a / b; }
};

// no-standalone -- a pointer parameter (ordinary Silver states that it requires a non-null pointer)
int deref(const int* p) { return *p / 2; }

// no-standalone -- a reference parameter
int by_ref(const int& x) { return x / 2; }

// no-standalone -- an object parameter
int field_half(Pair p) { return p.a / 2; }

// no-standalone: field_quot(Pair{1, 0}) -- divides by a field
int field_quot(Pair p) { return p.a / p.b; }

// ---- Forms of declaration ------------------------------------------------------------

// no-standalone [thalf<int>] -- a function template; the instance used below
template <class T> T thalf(T x) { return x / 2; }

// no-standalone -- calls a template instance
int use_thalf(int x) { return thalf(x); }

// no-standalone: defaulted(1) -- the default argument is 0
int defaulted(int x, int y = 0) { return x / y; }

// no-standalone -- variadic
int variadic(int x, ...) { return x / 2; }

// no-standalone -- no parameters
int no_params() { return 2147483647 / 2; }

// no-standalone -- nine parameters
int nine(int a, int b, int c, int d, int e, int f, int g, int h, int i) {
  return a / 9 + b / 9 + c / 9 + d / 9 + e / 9 + f / 9 + g / 9 + h / 9 + i / 9;
}

// never-silver unchecked [no_sanitize_succ]: no_sanitize_succ(INT_MAX) -- INT_MAX + 1; the attribute only silences the run-time check
__attribute__((no_sanitize("undefined"))) int no_sanitize_succ(int x) { return x + 1; }
