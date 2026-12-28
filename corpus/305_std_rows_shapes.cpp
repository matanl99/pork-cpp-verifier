// Rader i std.txt som träffade fel överlagring (granskning 2026-12-04):
// C4 positionsraderna för insert/emplace gällde också optional::emplace(first,
// last); C5 std::move(first, last, out) med move_iterator blev identity.
// LocalCheck avvisar formerna av andra skäl; lånemodellens egen dom prövas.
#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// rules: STN-62
// emplace gives access into o (writeAccess): it borrows o, and the reset
// ends the loan.
// expect: not-stone: loans: changes 'o' while 'it' borrows 'o[*][*]' and is used later
int emplace_range_into_optional(const std::vector<int>& v) {
  std::optional<std::vector<int>> o;
  auto it = o.emplace(v.begin(), v.end()).begin();
  o.reset();
  return *it;
}

// rules: STN-62
// expect: stone: assuming
int insert_at_position(std::vector<int>& v, int x) {
  auto it = v.insert(v.begin(), x);
  return *it;
}

// rules: STN-62
// expect: stone: assuming
int insert_into_string(std::string& s) {
  auto it = s.insert(s.begin(), 'a');
  return *it;
}

// rules: STN-62
// expect: not-stone: side effect inside expression
// loans: rejected: of the call to 'std::move' may be the same object
void move_algorithm(std::vector<std::unique_ptr<int>>& src, std::vector<std::unique_ptr<int>>& dst) {
  std::move(std::make_move_iterator(src.begin()), std::make_move_iterator(src.end()), dst.begin());
}

// std::move(x) är fortfarande identity.
// rules: STN-62
// expect: stone: assuming
int move_value(std::vector<int> v) {
  std::vector<int> w = std::move(v);
  return static_cast<int>(w.size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"insert_at_position", [] { std::vector<int> v{1}; return insert_at_position(v, 3) == 3 ? 0 : 1; }},
    {"insert_into_string", [] { std::string s = "b"; return insert_into_string(s) == 'a' ? 0 : 1; }},
    {"move_value", [] { return move_value({1, 2}) == 2 ? 0 : 1; }})
#endif
