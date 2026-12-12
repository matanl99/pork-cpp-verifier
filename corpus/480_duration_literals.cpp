// the integer forms of the std::chrono duration literals (`2s` is
// operator""s<'2'>, a template over the literal's characters) are trusted
// like the floating forms and the string literals.
// std-trust: builtin
#include <chrono>
using namespace std::chrono_literals;

// rules: STN-4
// expect: stone: assuming std::chrono::duration::count, std::chrono::operator+, std::chrono_literals::operator""s, std::operator""ms
long long timeout_ms() {
  return (250ms + 3s).count();
}

// rules: STN-4
// expect: stone: assuming std::chrono::duration::count, std::operator""min
long long break_length() {
  return (15min).count();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"timeout_ms", [] { return timeout_ms() == 3250 ? 0 : 1; }},
               {"break_length", [] { return break_length() == 15 ? 0 : 1; }});
#endif
