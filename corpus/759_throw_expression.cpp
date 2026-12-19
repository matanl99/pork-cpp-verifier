// STN-220: a throw-expression as a branch of ?: is checked as a throw
// statement in that branch.
// std-trust: builtin

#include <stdexcept>
#include <string>
#include <vector>

// rules: STN-220
// expect: stone: assuming throws std::invalid_argument
int positive(int a) {
  return a > 0 ? a : throw std::invalid_argument("not positive");
}

// rules: STN-220
// expect: stone: assuming throws std::out_of_range
int percent(int a) {
  return a <= 100 && a >= 0 ? a : throw std::out_of_range("percent");
}

// rules: STN-220
// expect: stone: assuming throws std::invalid_argument
int both_checked(int a, int b) {
  return a > 0 ? (b > 0 ? a % 1000 + b % 1000 : throw std::invalid_argument("b")) : throw std::invalid_argument("a");
}

// The place comes from the other branch.
// rules: STN-220
// expect: stone: assuming
int at(const std::vector<int>& v, std::size_t i) {
  return i < v.size() ? v[i] : throw std::out_of_range("index");
}

// rules: STN-220
// expect: stone: assuming
std::string named(const std::string& s) {
  return s.empty() ? throw std::invalid_argument("empty name") : s;
}

struct Port {
  int number;
  // rules: STN-220
  // expect: stone: assuming throws std::out_of_range
  explicit Port(int n) : number(n > 0 && n < 65536 ? n : throw std::out_of_range("port")) {}
};

// rules: STN-220
// expect: stone: assuming throws std::out_of_range
int port_number(int n) {
  Port p(n);
  return p.number;
}

// rules: STN-220, STN-175
// expect: stone: assuming
int or_zero(int a) {
  try {
    return a > 0 ? a : throw std::invalid_argument("not positive");
  } catch (const std::invalid_argument&) {
    return 0;
  }
}

// The same rules as a throw statement: only a <stdexcept> type.
// rules: STN-220, STN-83
// expect: not-stone: throws something other than a <stdexcept> type with a string literal
int code(int a) {
  return a > 0 ? a : throw 7;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"positive", [] { return positive(3) == 3 ? 0 : 1; }},
               {"percent", [] { return percent(40) == 40 ? 0 : 1; }},
               {"both_checked", [] { return both_checked(2, 3) == 5 ? 0 : 1; }},
               {"at", [] { return at({4, 5}, 1) == 5 ? 0 : 1; }},
               {"named", [] { return named("x") == "x" ? 0 : 1; }},
               {"port_number", [] { return port_number(80) == 80 ? 0 : 1; }},
               {"or_zero", [] { return or_zero(-1) == 0 ? 0 : 1; }})
#endif
