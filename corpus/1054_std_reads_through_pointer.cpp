// STN-21: std code that only reads through a pointer argument does not
// modify it: std::get_if ([variant.get]) and the range constructors of
// std::string ([string.cons]) and std::vector ([sequence.reqmts]). Code of
// the program that the call reaches may still write through the pointer.

#include <array>
#include <charconv>
#include <string>
#include <variant>
#include <vector>

struct Walk { int steps; };
struct Rest { int minutes; };
struct Plan { std::variant<Walk, Rest> step; };

// rules: STN-21
// expect: stone: assuming std::get_if, type std::variant
const Walk* walk_of(Plan& p) { return std::get_if<Walk>(&p.step); }
// rules: STN-21
// expect: not-stone: loans: returns a loan of 'p.step[*]', which does not outlive the function
const Walk* walk_of_copy(Plan p) { return std::get_if<Walk>(&p.step); }
// rules: STN-21
// expect: stone: assuming
std::string digits(int value) {
  std::array<char, 16> buffer{};
  const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  return ec == std::errc{} ? std::string(buffer.data(), end) : std::string{"?"};
}
struct Mark { int v; };
// rules: STN-21
// expect: stone: assuming
int copied(std::array<Mark, 2>& a, int k) {
  return static_cast<int>(std::vector<Mark>(a.data(), a.data() + a.size()).size()) + k++;
}

// The program's own code reached from the call may write through the
// pointer: a T(T&) constructor that the range constructor calls.
struct Taker {
  int v;
  // rules: STN-21
  // expect: stone
  Taker(int x) : v(x) {}
  // rules: STN-21
  // expect: stone
  Taker(Taker& o) : v(o.v) { o.v = 0; }
};
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'std::vector<Taker>::vector<Taker *, void>' modifies its arguments
int taken(std::array<Taker, 2>& a, int k) {
  return static_cast<int>(std::vector<Taker>(a.data(), a.data() + a.size()).size()) + k++;
}
