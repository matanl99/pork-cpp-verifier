// pork-args: --stone-strict
using Byte = unsigned char;

// rules: STN-19
// expect: not-stone: implicit conversion
Byte narrow(int x) { return x; }

// rules: STN-19
// expect: not-stone: implicit conversion
unsigned sign_change(int x) { return x; }

// rules: STN-19
// expect: not-stone: implicit conversion
signed char signed_byte(Byte x) { return x; }

// rules: STN-19
// expect: not-stone: implicit conversion
char character(int x) { return x; }

// rules: STN-19
// expect: stone
int promote(Byte x) { return x; }

// rules: STN-19
// expect: stone
Byte maximum() { return 255; }

// rules: STN-19
// expect: not-stone: implicit conversion
Byte negative() { return -1; }

// rules: STN-19
// expect: stone
bool one() { return 1; }

// rules: STN-19
// expect: not-stone: implicit conversion
bool two() { return 2; }

// rules: STN-19
// expect: not-stone: implicit conversion
bool truth(int x) { return x; }

// rules: STN-19
// expect: not-stone: implicit conversion
bool pointer_value(const int* p) { return p; }

// rules: STN-19
// expect: stone
bool pointer_cast(const int* p) { return static_cast<bool>(p); }

// rules: STN-19
// expect: stone
int condition(const int* p, int n) {
  if (p && n) return *p;
  return 0;
}

// rules: STN-19
// expect: stone
Byte checked_byte(int x) {
  if (x < 0 || x > 255) return 0;
  return static_cast<Byte>(x);
}

// rules: STN-19
// expect: stone
Byte helper(int x) { return checked_byte(x); }

// rules: STN-19
// expect: stone
Byte functional(int x) { return Byte(x); }

// rules: STN-19
// expect: stone
Byte written_cast(int x) { return (Byte)x; }

// rules: STN-19
// expect: not-stone: implicit conversion
int argument(long x) { return checked_byte(x); }

// rules: STN-19
// expect: not-stone: implicit conversion
void assignment(short& x, int n) { x = n; }

// rules: STN-19
// expect: not-stone: implicit conversion
void compound(short& x, int n) { x += n; }

// rules: STN-19
// expect: not-stone: implicit conversion
bool mixed(int n, unsigned count) { return n < count; }

// rules: STN-19
// expect: not-stone: implicit conversion
int fractional(double x) { return x; }

// rules: STN-19
// expect: not-stone: implicit conversion
float rounded(int x) { return x; }

// rules: STN-19
// expect: stone
double precise(int x) { return x; }

// rules: STN-19
// expect: stone
float exact_constant() { return 16777216; }

// rules: STN-19
// expect: not-stone: implicit conversion
float rounded_constant() { return 16777217; }

// rules: STN-19
// expect: not-stone: implicit conversion
int in_lambda(int x) { return [](int n) -> short { return n; }(x); }

struct Small {
  Byte b;
  // rules: STN-19
  // expect: not-stone: implicit conversion
  Small(int x) : b(x) {}
};

// rules: STN-19
// expect: not-stone: implicit conversion
Byte guarded(int x) {
  if (x < 0 || x > 255) return 0;
  return x;
}

// rules: STN-19
// expect: stone
bool explicit_truth(int x) { return static_cast<bool>(x); }

// rules: STN-19
// expect: stone
int contextual(int n) { return n ? 1 : 0; }

// rules: STN-19
// expect: not-stone: implicit conversion
Byte overflow_byte() { return 256; }

// rules: STN-19
// expect: not-stone: implicit conversion
bool byte_truth(Byte b) { return b; }

// rules: STN-19
// expect: not-stone: implicit conversion
bool float_truth(double x) { return x; }

// rules: STN-19
// expect: stone
Byte bool_byte(bool b) { return b; }

// rules: STN-19
// expect: stone
bool compared(int n) { return n != 0; }

// rules: STN-19
// expect: stone
int floating_constant() { return 42.0; }

// rules: STN-19
// expect: not-stone: implicit conversion
int lost_fraction() { return 42.5; }

// rules: STN-19
// expect: stone
int cast_to_int(double x) { return static_cast<int>(x); }

// rules: STN-19
// expect: not-stone: implicit conversion
int generic_lambda(int x) { return [](auto n) -> short { return n; }(x); }

// What is chosen at compile time is not part of the rule: the condition of
// if constexpr is not run, only the branch it keeps.
// rules: STN-19
// expect: stone
int folded_compare() {
  if constexpr (-1 < 3u)
    return 7;
  else
    return 9;
}

// rules: STN-19
// expect: compare_with<-1>: stone
// expect: compare_with<2>: stone
template <int N> int compare_with() {
  if constexpr (N < 3u)
    return 7;
  else
    return 9;
}
// rules: STN-19
// expect: stone
int negative_instance() { return compare_with<-1>(); }
// rules: STN-19
// expect: stone
int positive_instance() { return compare_with<2>(); }

// rules: STN-19
// expect: stone
int folded_explicit() {
  if constexpr (static_cast<unsigned>(-1) > 3u)
    return 7;
  else
    return 9;
}

// The conversion of the condition itself to bool is a condition's.
// rules: STN-19
// expect: stone
int folded_int() {
  if constexpr (3)
    return 7;
  else
    return 9;
}

// A discarded branch is not run; the kept one is checked.
// rules: STN-19
// expect: stone
int discarded_narrow(long x) {
  if constexpr (false) {
    int y = x;
    return y;
  } else {
    return 9;
  }
}
// rules: STN-19
// expect: not-stone: implicit conversion from 'long' to 'int'
int kept_narrow(long x) {
  if constexpr (true) {
    int y = x;
    return y;
  } else {
    return 9;
  }
}

// A bit-field keeps only its width.
struct Bits {
  unsigned x : 3;
  int s : 4;
};
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_store(unsigned u) {
  Bits b{};
  b.x = u;
  return b.x;
}
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_compound(unsigned u) {
  Bits b{};
  b.x += u;
  return b.x;
}
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_constant() {
  Bits b{};
  b.x = 9;
  return b.x;
}
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_init(unsigned u) {
  Bits b{u, 0};
  return b.x;
}
// rules: STN-19
// expect: stone
int bitfield_fits() {
  Bits b{1, 2};
  int before = b.s;
  b.x = 7;
  b.s = -8;
  return static_cast<int>(b.x) + b.s + before;
}
// rules: STN-19
// expect: stone
int bitfield_cast(unsigned u) {
  Bits b{};
  b.x = static_cast<unsigned>(u & 7u);
  return static_cast<int>(b.x) + b.s;
}

// A cast to the field's type says nothing about its width; a mask does.
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_same_type_cast(unsigned u) {
  Bits b{};
  b.x = static_cast<unsigned>(u);
  return b.x;
}
// rules: STN-19
// expect: stone
int bitfield_masked(int i) {
  Bits b{};
  b.x = static_cast<unsigned>(i) & 7u;
  return static_cast<int>(b.x) + b.s;
}
// A mask counts only through conversions that keep its range: a signed
// char makes 255 into -1, and unsigned into 4294967295.
struct EightBits {
  unsigned x : 8;
};
// rules: STN-19
// expect: not-stone: to the 8-bit field 'x'
unsigned bitfield_mask_then_signed(unsigned u) {
  EightBits b{};
  b.x = static_cast<unsigned>(static_cast<signed char>(u & 255u));
  return b.x;
}
// rules: STN-19
// expect: stone
unsigned bitfield_through_unsigned_char(unsigned u) {
  EightBits b{static_cast<unsigned>(static_cast<unsigned char>(u))};
  return b.x;
}
struct MaskedByBraces {
  unsigned x : 3;
  // rules: STN-19
  // expect: stone
  explicit MaskedByBraces(unsigned u) : x{u & 7u} {}
};
struct MaskedByDefault {
  unsigned raw;
  unsigned x : 3 = raw & 7u;
};
// rules: STN-19
// expect: stone
unsigned bitfield_masked_default(unsigned u) {
  MaskedByDefault d{u};
  unsigned first = d.x;
  unsigned second = MaskedByBraces(u).x;
  return first + second;
}
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_through_conditional(bool c, unsigned u) {
  Bits b{};
  Bits d{};
  (c ? b.x : d.x) = u;
  return b.x + d.x;
}
struct Counted {
  int k;
};
struct CountedBits : Counted {
  unsigned x : 3;
};
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_after_base(unsigned u) {
  CountedBits d{{1}, u};
  return d.x;
}
enum class Five { a, b, c, d, e };
struct FiveBits {
  Five f : 2;
};
// rules: STN-19
// expect: not-stone: to the 2-bit field 'f'
Five bitfield_scoped_enum(Five v) {
  FiveBits b{Five::a};
  b.f = v;
  return b.f;
}

// A default member initializer runs in the constructor the compiler
// writes, whichever way the object is made.
struct Defaulted {
  unsigned u = -1;
};
struct Wrapper {
  Defaulted inner;
};
// rules: STN-19
// expect: not-stone: implicit conversion from 'int' to 'unsigned int'
unsigned implicit_constructor() {
  Defaulted d;
  return d.u;
}
// rules: STN-19
// expect: not-stone: implicit conversion from 'int' to 'unsigned int'
unsigned nested_constructor() {
  Wrapper w;
  return w.inner.u;
}

// Compile-time values in types, template arguments, constraints and
// constants outside the function are not part of the rule.
// rules: STN-19
// expect: pick<9>: stone
template <int N> int pick() { return N; }
// rules: STN-19
// expect: stone
int template_argument() { return pick<(-1 < 3u) ? 7 : 9>(); }
// rules: STN-19
// expect: stone
int array_bound() {
  int a[(-1 < 3u) ? 2 : 3] = {};
  return static_cast<int>(sizeof(a));
}
// rules: STN-19
// expect: stone
int sizeof_type() { return static_cast<int>(sizeof(char[(-1 < 3u) ? 2 : 3])); }
// rules: STN-19
// expect: stone
int local_enum() {
  enum { K = (-1 < 3u) ? 7 : 9 };
  return K;
}

template <int N>
  requires(N < 3u)
int constrained() {
  return 7;
}
// rules: STN-19
// expect: constrained<-1>: stone
template <int N> int constrained() { return 9; }
// A constraint is written with the parameter, as a body is with a variable.
// rules: STN-19
// expect: stone
int constraint_choice() { return constrained<-1>(); }

constexpr Byte kWrapped = 300;
constexpr Byte kFits = 200;
// rules: STN-19
// expect: stone
int wrapped_constant() { return kWrapped; }
// rules: STN-19
// expect: stone
int fitting_constant() { return kFits; }

// rules: STN-19
// expect: not-stone: implicit conversion from 'int' to 'unsigned int'
consteval unsigned lossy_at_compile_time(int n) { return n; }
// rules: STN-19
// expect: stone
unsigned consteval_call() { return lossy_at_compile_time(-1); }

// A bit-field stored with parentheses or by a constructor of its own.
// rules: STN-19
// expect: not-stone: to the 3-bit field 'x'
unsigned bitfield_paren(unsigned u) {
  Bits b(u, 0);
  return b.x;
}
struct Narrowed {
  unsigned x : 3;
  // rules: STN-19
  // expect: not-stone: to the 3-bit field 'x'
  explicit Narrowed(unsigned v) : x(v) {}
};
// rules: STN-19
// expect: not-stone: calls non-stone 'Narrowed::Narrowed'
unsigned bitfield_by_constructor(unsigned u) { return Narrowed(u).x; }

// A consteval function is checked as a function; its call is evaluated at
// compile time and is not part of the caller's rule.
struct Folded {
  // rules: STN-19
  // expect: not-stone: implicit conversion from 'int' to 'unsigned int'
  consteval unsigned value() const { return -1; }
};
// rules: STN-19
// expect: stone
unsigned consteval_member() { return Folded{}.value(); }

// A constraint that rules a template out is a choice at compile time.
template <class T>
int overloaded(T)
  requires(-1 < 3u)
{
  return 1;
}
// rules: STN-19
// expect: stone
int overloaded(long) { return 2; }
// rules: STN-19
// expect: stone
int plain_overload_chosen(int n) { return overloaded(n); }
