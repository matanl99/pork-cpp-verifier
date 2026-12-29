// std-trust: builtin
#include <cstdio>
#include <iostream>

// rules: STN-39, STN-170
// expect: stone: assuming output std::cout
void sign(bool hide) { std::cout << ("+42" + hide); }

// The second position is the terminating zero.
// rules: STN-39, STN-170
// expect: stone: assuming output puts
void dot(bool skip) { std::puts("." + skip); }

// rules: STN-39, STN-170
// expect: stone: assuming output printf
void suffix(int count) { std::printf("%s", "s" + (count == 1)); }

// rules: STN-39, STN-170
// expect: stone: assuming output std::cout
void embedded(bool skip) { std::cout << ("\0ok" + skip); }

// rules: STN-39, STN-170
// expect: not-stone
void past(bool skip) { std::cout << ("" + skip); }

// rules: STN-39, STN-170
// expect: not-stone
void integer(int distance) { std::puts("abc" + distance); }

// rules: STN-39, STN-170
// expect: not-stone
void other(const char* p, bool skip) { std::printf("%s", p + skip); }

// rules: STN-39, STN-170
// expect: not-stone
void promoted(bool skip) { std::cout << ("x" + +skip); }

struct Offset { operator bool() const; };

// rules: STN-39, STN-170
// expect: not-stone
void converted(Offset n) { std::puts("tag" + n); }

// rules: STN-20, STN-170
// expect: not-stone
void assign(bool b) { std::puts("tag" + (b = true)); }

// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering
const char* keep(bool skip) { return "xy" + skip; }

// rules: STN-39, STN-170
// expect: not-stone
void chained(bool a, bool b) { std::puts("x" + a + b); }
