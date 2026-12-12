// STN-170: a conditional expression between two ordinary string literals
// (a literal choice) is inserted or formatted like a literal. Each branch is
// terminated text with static storage. The condition is an expression of its
// own: it is read, and a side effect in it is rejected as anywhere else.
#include <format>
#include <iostream>
#include <print>
#include <sstream>
#include <string>

enum class Team { Home, Away };

// rules: STN-170
// expect: stone: assuming
std::string side(Team t) {
  std::ostringstream out;
  out << "team" << (t == Team::Home ? " (home)" : " (away)");
  return out.str();
}

// Nested, through parentheses.
// rules: STN-170
// expect: stone: assuming
void sign(int n) { std::cout << (n > 0 ? "pos" : (n < 0 ? "neg" : "zero")) << '\n'; }

// rules: STN-170
// expect: stone: assuming
void printed(bool b) { std::println("{}", b ? "yes" : "no"); }

// rules: STN-170
// expect: stone: assuming
std::string formatted(bool b) { return std::format("[{}]", b ? "on" : "off"); }

// rules: STN-170
// expect: stone: assuming
void to_parameter(std::ostream& os, bool b) { os << (b ? "on" : "off"); }

const char* text_of_elsewhere();

// One branch is a pointer from a call: not a literal choice.
// rules: STN-170
// expect: not-stone: inserts a value of type const char * into std::cout
void branch_is_call(bool b) { std::cout << (b ? "x" : text_of_elsewhere()); }

// One branch is a local array: not a literal choice, and its decay inside
// the choice is not followed (a char array is taken only as it stands).
// rules: STN-170
// expect: not-stone: unsupported cast: ArrayToPointerDecay
void branch_is_local_array(bool b) {
  const char a[] = "abc";
  std::cout << (b ? "x" : a);
}

// n is a value parameter that nothing borrows: the call cannot see it.
// rules: STN-170, STN-20
// expect: stone: assuming output std::cout
void condition_with_effect(int n) { std::cout << (++n > 1 ? "a" : "b"); }

// rules: STN-170
// expect: not-stone: argument 2 of 'std::println' has type const char *
void printed_call(bool b) { std::println("{}", b ? "x" : text_of_elsewhere()); }

#ifdef PORK_RUN
#include <pork/run.hpp>
const char* text_of_elsewhere() { return "elsewhere"; }
PORK_RUN_CASES(
    {"side", [] { return side(Team::Away) == "team (away)" ? 0 : 1; }},
    {"sign", [] { sign(-2); sign(0); return 0; }},
    {"printed", [] { printed(false); return 0; }},
    {"formatted", [] { return formatted(true) == "[on]" ? 0 : 1; }},
    {"to_parameter", [] { to_parameter(std::cout, true); return 0; }})
#endif
