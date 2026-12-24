// pork-args: --silver
// std-trust: builtin
//
// SLV-198: std::source_location is its line and column, unknown numbers in
// the model; file_name() and function_name() give a terminated text at each
// call, of at most the bound's characters, that a proof can rely on for
// nothing but its end.

#include <cassert>
#include <iostream>
#include <source_location>
#include <string_view>

// rules: SLV-198, STN-170
// expect: silver: assuming output std::cout, std::source_location text of size <= 16, std::source_location
void report(int a, std::source_location at = std::source_location::current()) {
  std::cout << at.file_name() << ":" << at.function_name() << ":" << at.line() << " a=" << a << "\n";
}

// rules: SLV-198
// expect: silver: assuming output std::cout, std::source_location text of size <= 16, std::source_location
void through_local(std::source_location at = std::source_location::current()) {
  const char* file = at.file_name();
  std::cout << file << "\n";
}

// rules: SLV-198
// expect: silver: assuming output std::cout, std::source_location text of size <= 16, std::source_location
void caller() { report(1); }

struct Event {
  std::source_location at;
  int code;
};
// rules: SLV-198
// expect: silver: assuming std::source_location
unsigned column_of(const Event& e) { return e.at.column() + static_cast<unsigned>(e.code > 0); }

// The line is not known.
// rules: SLV-198, SLV-3
// expect: stone: not silver (error): assertion 'at.line() == 5'
int fixed_line(int x, std::source_location at = std::source_location::current()) {
  int y = x / 2;
  assert(at.line() == 5);
  return y;
}

// Nor is anything in the text but its end.
// rules: SLV-198, SLV-3
// expect: stone: not silver (error): assertion 'std::string_view(at.file_name()).size() < 5'
int short_file(int x, std::source_location at = std::source_location::current()) {
  int y = x / 2;
  assert(std::string_view(at.file_name()).size() < 5);
  return y;
}

// Each call gives text of its own: one returned before stays as it was
// when the same expression runs again.
// rules: SLV-198, SLV-3
// expect: stone: not silver (error): assertion 'std::string_view(first).size() == std::string_view(second).size()'
void same_length(std::source_location a, std::source_location b) {
  const char* first = "x";
  const char* second = "x";
  for (int i = 0; i < 2; ++i) {
    const char* text = (i == 0 ? a : b).file_name();
    if (i == 0)
      first = text;
    else
      second = text;
  }
  assert(std::string_view(first).size() == std::string_view(second).size());
}
