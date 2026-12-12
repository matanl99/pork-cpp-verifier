// STN-83: a <stdexcept> type may be thrown with a std::string built at run
// time; the constructor copies the message ([std.exceptions]), and the
// expression that builds it is checked like any other.
// std-trust: builtin
#include <stdexcept>
#include <string>

int calls = 0;

// rules: STN-83
// expect: stone: assuming std::operator+, std::to_string, throws std::out_of_range
int built_message(int x) {
  if (x > 99) throw std::out_of_range("too large: " + std::to_string(x));
  return x;
}

// The local is destroyed while the exception leaves; the message is a copy.
// rules: STN-83
// expect: stone: assuming
int local_message(int x) {
  std::string text = "odd ";
  text += std::to_string(x);
  if (x % 2 != 0) throw std::domain_error(text);
  return x;
}

// The message is checked like any expression.
// rules: STN-83
// expect: not-stone: uses variable 'calls' with static storage
int global_message(int x) {
  if (x < 0) throw std::runtime_error(std::to_string(calls));
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"built_message", [] {
       try { built_message(120); } catch (const std::out_of_range& e) {
         return std::string(e.what()) == "too large: 120" ? 0 : 1; }
       return 1; }},
    {"local_message", [] {
       try { local_message(3); } catch (const std::domain_error& e) { return std::string(e.what()) == "odd 3" ? 0 : 1; }
       return 1; }});
#endif
