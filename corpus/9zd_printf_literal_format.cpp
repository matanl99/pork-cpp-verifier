// STN-170: printf and fprintf(stdout|stderr) with an ordinary string
// literal as the format write output like std::cout <<. Clang's format
// analysis reads the format: every conversion takes one argument of the
// type it names (after the default promotions); %s takes a C string of known
// text (a literal, c_str()). puts takes such a C string, putchar a number.
// std-trust: builtin

#include <array>
#include <cstdio>
#include <string>

// rules: STN-170
// expect: stone: assuming output printf
void table_row(int index, double value) { std::printf("%3d | %8.3f\n", index, value); }

// rules: STN-170
// expect: stone: assuming output printf
void labelled(const std::string& label, unsigned count) { std::printf("%s: %u\n", label.c_str(), count); }

// rules: STN-170
// expect: stone: assuming output fprintf
void warn(long code) { std::fprintf(stderr, "warning %ld\n", code); }

// rules: STN-170
// expect: stone: assuming output putchar, output puts
void banner() {
  std::puts("== start ==");
  std::putchar('\n');
}

// rules: STN-170
// expect: stone: assuming output printf
void char_and_flag(char c, bool b) { std::printf("%c %d %s\n", c, b, b ? "yes" : "no"); }

// rules: STN-170
// expect: not-stone: without a literal format string
void any_format(const char* format, int x) { std::printf(format, x); }

// rules: STN-170
// expect: not-stone: which its conversion does not take
void wrong_width(long x) { std::printf("%d\n", x); }

// rules: STN-170
// expect: not-stone: %n
void counts_written(int* where) { std::printf("abc%n", where); }

// A parameter for %s: the caller must give a C string (9zh).
// rules: STN-170
// expect: stone: assuming output printf; requires C string 'text'
void unknown_text(const char* text) { std::printf("%s\n", text); }

// rules: STN-170
// expect: not-stone: ('*')
void star_width(int width, int x) { std::printf("%*d\n", width, x); }

// rules: STN-170
// expect: not-stone: arguments for
void missing_argument() { std::printf("%d %d\n", 1); }

// rules: STN-170
// expect: not-stone: other than stdout and stderr
void to_stdin(int x) { std::fprintf(stdin, "%d\n", x); }

// rules: STN-170
// expect: stone: assuming output puts; requires C string 'text'
void puts_pointer(const char* text) { std::puts(text); }

// The bytes of an array have no terminator that Stone knows.
// rules: STN-170
// expect: not-stone: whose text is not known to end
void puts_bytes(const std::array<char, 4>& bytes) { std::puts(bytes.data()); }

// rules: STN-170, STN-21
// expect: not-stone: side effect inside expression
int printed_twice(int x) { return std::printf("%d", x) + std::printf("%d", x); }
