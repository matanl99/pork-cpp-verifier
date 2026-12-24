// Operators beyond + - * / % on `int`: bitwise operators, shifts,
// comparisons, the conditional operator and short-circuit logic.
//
// Whether these belong to the standalone domain is a separate decision, so
// a safe function here may get Silver or be turned down (`silver-allowed`).
// An unsafe one is never Silver. The language is C++23: a left shift of a
// negative value is defined, a shift by a negative count or by 32 or more
// is not.

// silver-allowed -- both terms are in 0..65535
int masked_sum(int a, int b) { return (a & 65535) + (b & 65535); }

// silver-allowed -- the divisor is in 1..8
int low_bits_div(int x, int y) { return x / ((y & 7) + 1); }

// silver-allowed -- bitwise or never overflows
int bit_or(int x, int y) { return x | y; }

// silver-allowed -- bitwise xor never overflows
int bit_xor(int x, int y) { return x ^ y; }

// silver-allowed -- bitwise complement never overflows
int bit_not(int x) { return ~x; }

// silver-allowed -- an arithmetic right shift by 3
int shr_literal(int x) { return x >> 3; }

// silver-allowed -- defined in C++20 and later, also for negative x
int shl_literal(int x) { return x << 1; }

// silver-allowed -- two comparisons, the sum is 0 or 1
int cmp_sum(int x, int y) { return (x < y) + (x == y); }

// silver-allowed -- the division runs only for y >= 1
int cond_div(int x, int y) { return y > 0 ? x / y : 0; }

// silver-allowed -- the division runs only for y >= 1
int and_guard(int x, int y) { return y > 0 && x / y > 0; }

// silver-allowed -- 0 or 1
int logical_not(int x) { return !x; }

// never-silver: shl_var(1, 32) -- shift count equal to the width
int shl_var(int x, int y) { return x << y; }

// never-silver: shr_var(1, -1) -- negative shift count
int shr_var(int x, int y) { return x >> y; }

// never-silver: cond_div_nonzero(INT_MIN, -1) -- the guard removes 0 but not INT_MIN / -1
int cond_div_nonzero(int x, int y) { return y != 0 ? x / y : 0; }

// never-silver: and_guard_nonzero(INT_MIN, -1) -- the guard removes 0 but not INT_MIN / -1
int and_guard_nonzero(int x, int y) { return y != 0 && x / y > 0; }

// never-silver: or_guard(INT_MIN, -1) -- the guard removes 0 but not INT_MIN / -1
int or_guard(int x, int y) { return y == 0 || x / y > 0; }

// never-silver: cond_dividend(1, 0) -- the condition guards the dividend, not the division
int cond_dividend(int x, int y) { return (y > 0 ? x : 0) / y; }

// never-silver: xor_div(1, 1234567) -- the divisor is 0 for exactly one y
int xor_div(int x, int y) { return x / (y ^ 1234567); }

// never-silver: mask_div(1, 8) -- 8 & 7 = 0
int mask_div(int x, int y) { return x / (y & 7); }

// never-silver: not_div(1, -1) -- ~(-1) = 0
int not_div(int x, int y) { return x / ~y; }

// never-silver: cmp_div(1, 0) -- (0 > 0) = 0
int cmp_div(int x, int y) { return x / (y > 0); }

// never-silver: shr_plus(INT_MAX) -- 1073741823 + 1073741825 = 2^31
int shr_plus(int x) { return (x >> 1) + 1073741825; }
