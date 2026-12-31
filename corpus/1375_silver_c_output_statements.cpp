// pork-args: --silver
//
// SLV-108: printf, fprintf to stdout or stderr, puts and putchar as a
// statement of their own. Stone (STN-170) has matched the literal format's
// conversions to the arguments, so Silver proves each argument's own
// evaluation; what is written leaves the program.

// std-trust: builtin
#include <cstdio>
#include <string>

// rules: SLV-108
// expect: silver: assuming output printf
void report(int count, double ratio) { std::printf("%d items, ratio %f\n", count, ratio); }

// rules: SLV-108
// expect: silver: assuming output fprintf
void warn(int code) { std::fprintf(stderr, "warning %d\n", code); }

// A run-time error in an argument stays an error.
// rules: SLV-108
// expect: stone: not silver (error): division by zero
void share(unsigned total, unsigned parts) { std::printf("%u each\n", total / parts); }

// rules: SLV-108
// expect: stone: not silver (error): arithmetic overflow on signed +
void next_id(int id) { std::fprintf(stdout, "next %d\n", id + 1); }

// %s with c_str() reads the string (bounded as every std::string input).
// rules: SLV-108
// expect: silver: std::string size <= 16
void greet(const std::string& name) { std::printf("hello %s\n", name.c_str()); }

// A suffix of a literal by a bool stays within the text.
// rules: SLV-108
// expect: silver: assuming output printf
void items(int n) { std::printf("%d item%s\n", n, "s" + (n != 1)); }

// rules: SLV-108
// expect: silver: assuming output putchar, output puts
void banner(bool loud) {
  std::puts("== start ==");
  if (loud) std::putchar('!');
}

// rules: SLV-108
// expect: stone: not silver (not supported yet): Silver does not handle the return value of 'printf' (use the call as a statement on its own) yet
int counted(int n) { return std::printf("%d\n", n); }
