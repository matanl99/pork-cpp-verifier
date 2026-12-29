// A defensive diagnostic on a path the proof excludes.
// pork-args: --silver
// std-trust: builtin
#include <cstdio>
#include <print>
#include <pork/annotations.hpp>

// rules: SLV-70, SLV-52, STN-170
// expect: silver: assuming output puts
int diagnostic(int level) {
    PORK_PRE(level <= 40);
    if (level <= 40) return level;
    // expect-warning: this statement is never reached (dead code)
    std::puts("level too high");
    // expect-warning: this statement is never reached (dead code)
    return 0;
}

// rules: SLV-70, SLV-52, STN-170
// expect: silver: assuming output putchar
void mark(int level) {
    PORK_PRE(level >= 0);
    // expect-warning: this statement is never reached (dead code)
    if (level < 0) std::putchar('!');
}

// rules: SLV-70, SLV-52, STN-170
// expect: silver: assuming output std::println
void report(int level) {
    PORK_PRE(level >= 0);
    // expect-warning: this statement is never reached (dead code)
    if (level < 0) std::println(stderr, "status {}", 7);
}

// rules: SLV-70, SLV-52, STN-170
// expect: stone: not silver: line 39 is never reached
void variable(int level, int x) {
    PORK_PRE(level >= 0);
    if (level < 0) std::putchar(x);
}

// rules: SLV-70, SLV-52, STN-170
// expect: stone: not silver: line 46 is never reached
void division(int level, int x) {
    PORK_PRE(level >= 0);
    if (level < 0) std::println("{}", 8 / x);
}

namespace audit {
// A matching name is insufficient, even with a literal argument.
// rules: SLV-18
// expect: silver: assuming output std::println
void putchar(int x) { PORK_PRE(x > 0); std::println("{}", x); }

// rules: SLV-70, SLV-52
// expect: stone: not silver: line 59 is never reached
void calls_user(int level) {
    PORK_PRE(level >= 0);
    if (level < 0) putchar(0);
}
}

// A second statement with a possible error keeps the whole verdict.
// rules: SLV-70, SLV-52, STN-170
// expect: stone: not silver: line 69 is never reached
int mixed(int level, int x) {
    PORK_PRE(level >= 0);
    if (level < 0) {
        std::puts("invalid input");
        return 1 / x;
    }
    return level;
}
