// A table that never changes, read by index: a const array at namespace
// scope of value types that only the library's code builds, or an ordinary
// string literal. The size is known, so whether the index is inside is
// Silver's question, as for every other array.
// std-trust: builtin

#include <string>

const std::string seasons[] = {"winter", "spring", "summer", "autumn"};

// rules: STN-22, STN-75
// expect: stone: assuming initialized global seasons
std::string season(int quarter) { return seasons[quarter % 4]; }

// rules: STN-75
// expect: stone
char hex_digit(unsigned v) { return "0123456789abcdef"[v & 15u]; }

std::string moods[] = {"calm", "busy"};

// A table that may change is still a global with static storage.
// rules: STN-22
// expect: not-stone: unsupported expression: ArraySubscriptExpr
std::string mood(int i) { return moods[i]; }

// rules: STN-4
// expect: stone: assuming std::to_string
std::string make_label(int n) { return std::to_string(n); }
const std::string labels[] = {make_label(1), make_label(2)};

// A table built by a function of the program's own: its order of
// initialization is not the library's.
// rules: STN-22
// expect: not-stone: unsupported expression: ArraySubscriptExpr
std::string label(int i) { return labels[i]; }

int tick = 0;

// The index is checked as any expression.
// rules: STN-20
// expect: not-stone: side effect inside expression: ++
char next_digit() { return "0123456789"[tick++ % 10]; }
