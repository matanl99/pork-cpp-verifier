// STN-170, STN-215: file_name() and function_name() of a
// std::source_location are terminated text with static storage: known C
// strings, as typeid(x).name() is, also through a local `const char*`.
// std-trust: builtin

#include <cstdio>
#include <iostream>
#include <source_location>

// rules: STN-170
// expect: stone: assuming output std::cout, std::source_location
void where(int a, std::source_location at = std::source_location::current()) {
  std::cout << at.file_name() << ":" << at.function_name() << ":" << at.line() << " a=" << a << "\n";
}

// rules: STN-170
// expect: stone: assuming output std::cout, std::source_location
void through_local(std::source_location at = std::source_location::current()) {
  const char* file = at.file_name();
  std::cout << file << "\n";
}

// rules: STN-170
// expect: stone: assuming output puts, std::source_location
void with_puts(std::source_location at = std::source_location::current()) { std::puts(at.function_name()); }

// rules: STN-170
// expect: stone: assuming output printf, std::source_location
void with_printf(std::source_location at = std::source_location::current()) {
  std::printf("%s:%u\n", at.file_name(), at.line());
}

// A char of the text is still read only through a span or string_view.
// rules: STN-170
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char first_char(std::source_location at = std::source_location::current()) { return at.file_name()[0]; }

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'text'
void show(const char* text) { std::cout << text << "\n"; }
// rules: STN-170
// expect: stone: assuming output std::cout, std::source_location
void as_argument(std::source_location at = std::source_location::current()) { show(at.function_name()); }
