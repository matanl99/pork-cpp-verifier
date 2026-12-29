// std-trust: builtin
#include <cstdio>

#if __has_include(<experimental/source_location>)
#include <experimental/source_location>
using Location = std::experimental::source_location;

// rules: STN-215
// expect: stone: assuming
unsigned line(Location at = Location::current()) { return at.line(); }

// rules: STN-215
// expect: stone: assuming
unsigned column(const Location& at = Location::current()) { return at.column(); }

// rules: STN-215
// expect: stone: assuming
unsigned implicit_site() { return line() + column(); }

// rules: STN-215
// expect: stone: assuming
unsigned explicit_site() {
  auto here = Location::current();
  return line(here) + column(Location::current());
}

// rules: STN-215, STN-170
// expect: stone: assuming
void names(Location at) {
  std::puts(at.file_name());
  std::puts(at.function_name());
}

// rules: STN-215
// expect: not-stone: returns a loan
const char* escape() { return Location::current().file_name(); }

#ifdef __GLIBCXX__
// rules: STN-215
// expect: not-stone: explicit implementation arguments
unsigned override_text(const char* name) { return Location::current(name).line(); }
#endif
#endif

namespace other {
struct source_location {
  const char* text;
  const char* file_name() const;
};
}

// rules: STN-215
// expect: not-stone: text is not known to end
void unrelated(other::source_location at) { std::puts(at.file_name()); }
