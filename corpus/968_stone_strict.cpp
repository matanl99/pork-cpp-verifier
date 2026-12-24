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
