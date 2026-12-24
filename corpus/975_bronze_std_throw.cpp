// A std function whose exception its arguments decide (a checked access,
// a position, an empty optional) is an exit as a throw is (BRZ-2): a caller
// that catches it sees the outputs as they are at the call.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

// out_of_range for i past the end: out keeps its entry value then.
// rules: BRZ-2
// expect: stone: not bronze: out depends on i, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void checked_index(int& out, int a, const std::vector<int>& v, std::size_t i) {
  PORK_DEPENDS(out, a);
  (void)v.at(i);
  out = a;
}

// Allowed when the requirement names what decides the throw and the entry
// value.
// rules: BRZ-2
// expect: bronze: assuming
void checked_index_allowed(int& out, int a, const std::vector<int>& v, std::size_t i) {
  PORK_DEPENDS(out, a, v, i, out);
  (void)v.at(i);
  out = a;
}

// The write before the call has an effect: a caller that catches sees it
// (BRZ-7 does not call it unused).
// rules: BRZ-2, BRZ-7
// expect: stone: not bronze: out depends on o, which PORK_DEPENDS does not allow;
// expect-violation
void value_after_write(int& out, int a, const std::optional<int>& o) {
  PORK_DEPENDS(out, a);
  out = a;
  (void)o.value();
  out = a + 1;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void position(int& out, int a, const std::string& s, std::size_t p) {
  PORK_DEPENDS(out, a);
  (void)s.substr(p);
  out = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow (+1 more)
// expect-violation
void alternative(int& out, int a, const std::variant<int, long>& v) {
  PORK_DEPENDS(out, a);
  (void)std::get<int>(v);
  out = a;
}

// Not exits: an unchecked index, a position left to its default, value_or,
// and a call in a noexcept function, where the exception ends the program.
// rules: BRZ-2
// expect: bronze: assuming
void unchecked(int& out, int a, const std::vector<int>& v, std::size_t i) {
  PORK_DEPENDS(out, a);
  (void)v[i];
  out = a;
}
// rules: BRZ-2
// expect: bronze: assuming
void whole(int& out, int a, const std::string& s) {
  PORK_DEPENDS(out, a);
  (void)s.substr();
  out = a;
}
// rules: BRZ-2
// expect: bronze: assuming
void with_default(int& out, int a, const std::optional<int>& o) {
  PORK_DEPENDS(out, a);
  (void)o.value_or(0);
  out = a;
}
// rules: BRZ-2
// expect: bronze: assuming
void in_noexcept(int& out, int a, const std::vector<int>& v, std::size_t i) noexcept {
  PORK_DEPENDS(out, a);
  (void)v.at(i);
  out = a;
}

// A caller that catches the exception: Stone (STN-175).
// rules: BRZ-2
// expect: stone: assuming
int caller(const std::vector<int>& v, std::size_t i) {
  int out = 7;
  try {
    checked_index(out, 1, v, i);
  } catch (const std::out_of_range&) {
    return out;
  }
  return out;
}
