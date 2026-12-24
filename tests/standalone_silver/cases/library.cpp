// Functions in a file that includes library headers.

#include <cstdint>
#include <cstdlib>

// silver-allowed -- a plain int expression after library includes
int after_include_half(int x) { return x / 2; }

// never-silver: after_include_quot(1, 0) -- division by zero
int after_include_quot(int x, int y) { return x / y; }

// no-standalone -- a library type alias
std::int32_t fixed_half(std::int32_t x) { return x / 2; }

// no-standalone: lib_abs(INT_MIN) -- abs(INT_MIN) does not fit
int lib_abs(int x) { return std::abs(x); }

// no-standalone unchecked: lib_div(1, 0) -- std::div divides by zero
int lib_div(int x, int y) { return std::div(x, y).quot; }
