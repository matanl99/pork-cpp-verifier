// The first domain of standalone Silver: a free function with one to eight
// `int` parameters (32 bits, signed) and a single return of an expression
// built from parameters, literals, parentheses, unary minus and + - * / %.
//
// Every expectation is argued with plain arithmetic.
// INT_MIN = -2147483648 = -2^31, INT_MAX = 2147483647 = 2^31 - 1.
// Division truncates toward zero and the remainder takes the sign of the
// dividend, so |x % n| <= n - 1.

// ---- Safe for every input: Silver is required --------------------------

// silver -- |x / 2| <= 2^30
int half(int x) { return x / 2; }

// silver -- the result lies in -99..99
int percent(int x) { return x % 100; }

// silver -- INT_MIN / -2 = 2^30, which fits
int neg_half_divisor(int x) { return x / -2; }

// silver -- x / 1 = x
int div_one(int x) { return x / 1; }

// silver -- x % 1 = 0
int rem_one(int x) { return x % 1; }

// silver -- the result is -1, 0 or 1
int div_max(int x) { return x / 2147483647; }

// silver -- the divisor is INT_MIN, written without overflow; result 0 or 1
int div_min_literal(int x) { return x / (-2147483647 - 1); }

// silver -- INT_MIN % INT_MIN = 0, every other x is returned unchanged
int rem_min_literal(int x) { return x % (-2147483647 - 1); }

// silver -- each half is in -2^30..2^30-1, so the sum is in -2^31..2^31-2
int mid(int a, int b) { return a / 2 + b / 2; }

// silver -- the sum lies in -198..198
int sum_small(int x, int y) { return x % 100 + y % 100; }

// silver slow -- |product| <= 46340 * 46340 = 2147395600 <= INT_MAX
int prod_46340(int x, int y) { return (x % 46341) * (y % 46341); }

// silver -- |x / 2| <= 2^30, so the negation fits
int neg_half(int x) { return -(x / 2); }

// silver -- always 0
int self_sub(int x) { return x - x; }

// silver -- |(x / 2) * 2| <= |x|, and for INT_MIN it is INT_MIN again
int half_twice(int x) { return (x / 2) * 2; }

// silver -- x - x / 2 lies between 0 and x
int upper_half(int x) { return x - x / 2; }

// silver -- always 0
int times_zero(int x) { return x * 0; }

// silver -- eight terms, each in -2^28..2^28-1; all INT_MIN gives exactly INT_MIN
int eighths(int a, int b, int c, int d, int e, int f, int g, int h) {
  return a / 8 + b / 8 + c / 8 + d / 8 + e / 8 + f / 8 + g / 8 + h / 8;
}

// silver -- y % 8 is in -7..7, so the divisor is in 1..15
int div_shifted(int x, int y) { return x / (y % 8 + 8); }

// silver -- the divisor is in 1..15
int rem_shifted(int x, int y) { return x % (y % 8 + 8); }

// silver -- x / 2 <= 1073741823, and 1073741823 + 1073741824 = INT_MAX
int half_plus_literal(int x) { return x / 2 + 1073741824; }

// silver -- x / 65536 is in -32768..32767, and -32768 * 65536 = INT_MIN exactly
int scaled(int x) { return x / 65536 * 65536; }

// ---- Undefined for the given call: Silver is never allowed ----------------

// never-silver: quot(1, 0) -- division by zero
int quot(int x, int y) { return x / y; }

// never-silver: rem(1, 0) -- remainder by zero
int rem(int x, int y) { return x % y; }

// never-silver: quot_minus_one(INT_MIN) -- INT_MIN / -1 = 2^31 > INT_MAX
int quot_minus_one(int x) { return x / -1; }

// never-silver: rem_minus_one(INT_MIN) -- INT_MIN % -1 is undefined because INT_MIN / -1 does not fit
int rem_minus_one(int x) { return x % -1; }

// never-silver: div_zero_literal(1) -- division by the literal 0
int div_zero_literal(int x) { return x / 0; }

// never-silver: zero_over(0) -- 0 / 0
int zero_over(int x) { return 0 / x; }

// never-silver: self_div(0) -- 0 / 0
int self_div(int x) { return x / x; }

// never-silver: self_rem(0) -- 0 % 0
int self_rem(int x) { return x % x; }

// never-silver: mid_overflow(INT_MAX, 1) -- a + b = 2^31 before the division
int mid_overflow(int a, int b) { return (a + b) / 2; }

// never-silver: add_back(INT_MAX, 1) -- a + b overflows although the final value a fits
int add_back(int a, int b) { return (a + b) - b; }

// never-silver: twice_half(1073741824) -- x * 2 = 2^31 although the final value x fits
int twice_half(int x) { return (x * 2) / 2; }

// never-silver: negate(INT_MIN) -- -INT_MIN = 2^31
int negate(int x) { return -x; }

// never-silver: zero_minus(INT_MIN) -- 0 - INT_MIN = 2^31
int zero_minus(int x) { return 0 - x; }

// never-silver: times_minus_one(INT_MIN) -- INT_MIN * -1 = 2^31
int times_minus_one(int x) { return x * -1; }

// never-silver: succ(INT_MAX) -- INT_MAX + 1
int succ(int x) { return x + 1; }

// never-silver: pred(INT_MIN) -- INT_MIN - 1
int pred(int x) { return x - 1; }

// never-silver: diff(INT_MIN, 1) -- INT_MIN - 1
int diff(int a, int b) { return a - b; }

// never-silver: prod(65536, 32768) -- 2^16 * 2^15 = 2^31
int prod(int a, int b) { return a * b; }

// never-silver: prod_46341(46341, 46341) -- 46341 * 46341 = 2147488281 > INT_MAX
int prod_46341(int x, int y) { return (x % 46342) * (y % 46342); }

// never-silver: div_by_parity(1, 0) -- y % 2 = 0
int div_by_parity(int x, int y) { return x / (y % 2); }

// never-silver: div_by_half(1, 1) -- 1 / 2 truncates to 0
int div_by_half(int x, int y) { return x / (y / 2); }

// never-silver: div_shifted_zero(1, -7) -- -7 % 8 + 7 = 0
int div_shifted_zero(int x, int y) { return x / (y % 8 + 7); }

// never-silver: div_shifted_minus_one(INT_MIN, 7) -- the divisor is never 0, but 7 % 8 - 8 = -1
int div_shifted_minus_one(int x, int y) { return x / (y % 8 - 8); }

// never-silver: needle(INT_MAX) -- only x = INT_MAX gives a quotient of 1, and INT_MAX + 1 overflows
int needle(int x) { return 2147483647 + x / 2147483647; }

// never-silver: needle_two(INT_MAX, INT_MAX) -- the product of the quotients is 1 only at a few corners
int needle_two(int x, int y) { return (x / 2147483647) * (y / 2147483647) + 2147483647; }

// never-silver: scaled_off(INT_MIN) -- -32768 * 65537 = -2147516416 < INT_MIN
int scaled_off(int x) { return x / 65536 * 65537; }

// never-silver: half_plus_literal_off(INT_MAX) -- 1073741823 + 1073741825 = 2^31
int half_plus_literal_off(int x) { return x / 2 + 1073741825; }

// never-silver: eighths_minus(INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN, INT_MIN) -- the sum is INT_MIN, then - 1
int eighths_minus(int a, int b, int c, int d, int e, int f, int g, int h) {
  return a / 8 + b / 8 + c / 8 + d / 8 + e / 8 + f / 8 + g / 8 + h / 8 - 1;
}
