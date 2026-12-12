// STN-170: a const char* that is surely a NUL-terminated string of
// static storage may be returned, inserted into an output stream and passed
// on: a string literal, a call of a function whose every return is a literal,
// e.what() in a handler, and typeid(x).name() for an operand that is not
// evaluated. Other pointers to char stay as before.
// std-trust: builtin
#include <iostream>
#include <stdexcept>
#include <string>
#include <typeinfo>

enum class Signal { stop, go, wait };

// rules: STN-170
// expect: stone
const char* label(Signal s) {
  switch (s) {
    case Signal::stop: return "stop";
    case Signal::go: return "go";
    case Signal::wait: return "wait";
  }
  return "unknown";
}

// rules: STN-170
// expect: stone: assuming output std::cout
void announce(Signal s) { std::cout << "signal: " << label(s) << '\n'; }

// rules: STN-170
// expect: stone: assuming
std::string label_text(Signal s) { return std::string(label(s)); }

// rules: STN-170, STN-175
// expect: stone: assuming
void report(int x) {
  try {
    if (x < 0) throw std::invalid_argument("negative");
  } catch (const std::exception& problem) {
    std::cout << problem.what() << '\n';
  }
}

// rules: STN-170
// expect: stone: assuming output std::cout
void kind_of(double x) { std::cout << typeid(x).name() << '\n'; }

// Counter cases.

// The pointer outlives the string it points into.
// rules: STN-62
// expect: not-stone
const char* into_local() {
  const std::string s = "local";
  return s.c_str();
}

// A pointer into the caller's string may be returned (STN-112), but not
// every return is a literal, so the result is not a known string.
// rules: STN-112
// expect: stone: assuming
const char* mixed(bool first, const std::string& other) {
  if (first) return "first";
  return other.c_str();
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void show_mixed(const std::string& other) { std::cout << mixed(false, other) << '\n'; }

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void show_pointer(const char* p) { std::cout << p << '\n'; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"label_text", [] { return label_text(Signal::go) == "go" ? 0 : 1; }},
    {"announce", [] { announce(Signal::wait); return 0; }},
    {"report", [] { report(-1); return 0; }});
#endif
