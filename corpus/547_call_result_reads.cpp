// STN-21: what reads only the result of the one call with a
// side effect (a field of it, a const call on it) is no other operand, and
// the range of a range-for is a whole initialiser of its own.
// std-trust: builtin
#include <expected>
#include <optional>
#include <vector>

struct Err {
  std::vector<int> errors;
};
struct Bag {
  std::vector<int> v;
};
struct Holder {
  Bag bag;
  int count = 0;
  // rules: STN-21
  // expect: stone: assuming
  Bag& get() { return bag; }
  // rules: STN-21
  // expect: stone: assuming
  Bag& bump() {
    ++count;
    bag.v.push_back(count);
    return bag;
  }
};

// The range of a range-for: a non-const access.
// rules: STN-21
// expect: stone: assuming
int over_error(std::expected<int, Err> r) {
  if (r) return 0;
  int n = 0;
  for (int x : r.error().errors) n += x;
  return n;
}
// rules: STN-21
// expect: stone: assuming
int over_element(std::vector<std::vector<int>> v) {
  if (v.empty()) return 0;
  int n = 0;
  for (int x : v[0]) n += x;
  return n;
}
// rules: STN-21
// expect: stone: assuming
int over_optional(std::optional<std::vector<int>> o) {
  if (!o) return 0;
  int n = 0;
  for (int x : *o) n += x;
  return n;
}
// A user accessor that is not const.
// rules: STN-21
// expect: stone: assuming
std::size_t result_size(Holder h) { return h.get().v.size(); }
// rules: STN-21
// expect: stone: assuming
int result_bound(Holder h) {
  auto& v = h.get().v;
  int n = 0;
  for (int x : v) n += x;
  return n;
}
// rules: STN-21
// expect: stone: assuming
int over_result(Holder h) {
  int n = 0;
  for (int x : h.get().v) n += x;
  return n;
}

// Still rejected: another operand reads what the call may change.
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Holder::get' modifies its arguments (next to a call with a side effect only locals and value parameters may be used; 'h.bag.v.size()' is an object)
std::size_t also_reads(Holder h) { return h.get().v.size() + h.bag.v.size(); }
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Holder::bump' modifies its arguments (the expression also reads 'h.count'
int index_reads(Holder h) { return h.bump().v[static_cast<std::size_t>(h.count) - 1]; }
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Holder::bump' modifies its arguments (two calls with side effects in one expression
std::size_t two_calls(Holder h) { return h.bump().v.size() + h.bump().v.size(); }
// The loop's borrow of the result is the loan model's.
// rules: STN-21
// expect: not-stone: loans: changes 'h.bag.v' while the range-for iterator borrows 'h.bag.v[*]'
int changes_while_looping(Holder h) {
  int n = 0;
  for (int x : h.get().v) {
    h.bag.v.push_back(x);
    n += x;
  }
  return n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"over_error", [] { return over_error(std::unexpected(Err{{1, 2}})) == 3 ? 0 : 1; }},
               {"over_element", [] { return over_element({{1, 2}}) == 3 ? 0 : 1; }},
               {"over_optional", [] { return over_optional(std::vector<int>{1, 2}) == 3 ? 0 : 1; }},
               {"result_size", [] { return result_size(Holder{Bag{{1, 2}}, 0}) == 2 ? 0 : 1; }},
               {"result_bound", [] { return result_bound(Holder{Bag{{1, 2}}, 0}) == 3 ? 0 : 1; }},
               {"over_result", [] { return over_result(Holder{Bag{{1, 2}}, 0}) == 3 ? 0 : 1; }})
#endif
