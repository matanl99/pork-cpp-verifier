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

// The condition of if constexpr chooses the branch: a conversion in it that
// changes a value chooses another one.
// rules: STN-19
// expect: not-stone: implicit conversion from 'int' to 'unsigned int'
int folded_compare() {
  if constexpr (-1 < 3u)
    return 7;
  else
    return 9;
}

// rules: STN-19
// expect: compare_with<-1>: not-stone: implicit conversion from 'int' to 'unsigned int'
// expect: compare_with<2>: stone
template <int N> int compare_with() {
  if constexpr (N < 3u)
    return 7;
  else
    return 9;
}
// rules: STN-19
// expect: not-stone: calls non-stone 'compare_with<-1>'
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
