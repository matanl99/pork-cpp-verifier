// STN-37: a choice between two lvalues, read as a whole, reads each branch:
// the accessors in it (operator*, error(), operator[]) are reads.
// std-trust: builtin

#include <expected>
#include <optional>
#include <vector>

// rules: STN-37
// expect: stone: assuming std::expected
int value_or_error(std::expected<int, int> e) { return e ? *e : e.error(); }

// rules: STN-37
// expect: stone: assuming std::expected
int checked_value_or_error(std::expected<int, int> e) { return e.has_value() ? e.value() : e.error(); }

// rules: STN-37
// expect: stone: assuming std::optional
int first_set(std::optional<int> o, std::optional<int> p) { return o ? *o : (p ? *p : 0); }

// rules: STN-37
// expect: stone: assuming std::vector
int front_of(std::vector<int> v, std::vector<int> w) {
  if (v.empty() && w.empty()) return 0;
  return v.empty() ? w[0] : v[0];
}

// Written through the choice it stays a write.
// rules: STN-37, STN-21
// expect: not-stone: side effect inside expression
int bump_and_read(std::vector<int>& v, bool left) {
  if (v.size() < 2) return 0;
  return (left ? v[0] : v[1]) = 1, v[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"value_or_error", [] {
                  return value_or_error(3) == 3 && value_or_error(std::unexpected(4)) == 4 ? 0 : 1;
                }},
               {"checked_value_or_error", [] { return checked_value_or_error(std::unexpected(5)) == 5 ? 0 : 1; }},
               {"first_set", [] { return first_set(std::nullopt, 2) == 2 ? 0 : 1; }},
               {"front_of", [] { return front_of({}, {7}) == 7 ? 0 : 1; }})
#endif
