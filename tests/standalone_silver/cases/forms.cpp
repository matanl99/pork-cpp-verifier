// Plain `int` expressions in other spellings: aliases, qualifiers,
// specifiers, namespaces, attributes and macros. Whether a spelling is in the
// standalone domain is a separate decision (`silver-allowed`). The arithmetic
// decides the rest: an unsafe function is never Silver.

typedef int i32;
#define DIV(a, b) ((a) / (b))
#define NEXT(a) ((a) + 1)

// silver-allowed -- an alias of int; |x / 2| <= 2^30
i32 alias_half(i32 x) { return x / 2; }

// never-silver: alias_quot(1, 0) -- division by zero
i32 alias_quot(i32 x, i32 y) { return x / y; }

// silver-allowed -- a const parameter
int const_param(const int x) { return x / 2; }

// silver-allowed -- `signed` is int
signed signed_half(signed x) { return x / 2; }

// silver-allowed -- internal linkage
static int static_half(int x) { return x / 2; }

// silver-allowed -- inline
inline int inline_half(int x) { return x / 2; }

// silver-allowed -- constexpr
constexpr int constexpr_half(int x) { return x / 2; }

// never-silver: constexpr_succ(INT_MAX) -- INT_MAX + 1 at run time
constexpr int constexpr_succ(int x) { return x + 1; }

// silver-allowed -- noexcept
int noexcept_half(int x) noexcept { return x / 2; }

// never-silver: noexcept_quot(1, 0) -- division by zero
int noexcept_quot(int x, int y) noexcept { return x / y; }

// silver-allowed -- trailing return type
auto trailing_half(int x) -> int { return x / 2; }

// silver-allowed -- deduced return type
auto deduced_half(int x) { return x / 2; }

// never-silver: deduced_succ(INT_MAX) -- INT_MAX + 1
auto deduced_succ(int x) { return x + 1; }

// silver-allowed -- an unnamed parameter
int unnamed_first(int, int y) { return y / 2; }

// silver-allowed -- an attribute without effect on the value
[[nodiscard]] int nodiscard_half(int x) { return x / 2; }

// never-silver: nodiscard_succ(INT_MAX) -- INT_MAX + 1
[[nodiscard]] int nodiscard_succ(int x) { return x + 1; }

// silver-allowed -- the division comes from a macro
int macro_half(int x) { return DIV(x, 2); }

// never-silver: macro_quot(1, 0) -- division by zero inside a macro
int macro_quot(int x, int y) { return DIV(x, y); }

// never-silver: macro_next(INT_MAX) -- the addition is hidden in a macro
int macro_next(int x) { return NEXT(x) / 2; }

namespace units {
// silver-allowed [units::ns_half] -- in a namespace
int ns_half(int x) { return x / 2; }

// never-silver [units::ns_succ]: units::ns_succ(INT_MAX) -- INT_MAX + 1
int ns_succ(int x) { return x + 1; }
}  // namespace units

extern "C" {
// silver-allowed -- C linkage
int c_half(int x) { return x / 2; }

// never-silver: c_quot(1, 0) -- division by zero
int c_quot(int x, int y) { return x / y; }
}
