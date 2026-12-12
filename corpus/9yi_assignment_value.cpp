// STN-20: an assignment of a number whose value is used, as the outermost
// operator where a call with a side effect may stand: its right operand is
// sequenced before the left and before the store ([expr.ass]/1).
// std-trust: builtin

#include <vector>

struct Board {
  int cells[4];
  int count = 0;
  // rules: STN-20
  // expect: stone
  void clear_first() { count = cells[0] = 0; }
  // rules: STN-20
  // expect: stone
  int set_count(int n) { return count = n; }
  // Unsequenced: + does not order its operands (UB).
  // rules: STN-20
  // expect: not-stone: side effect inside expression: =
  int unsequenced() { return count + (count = 1); }
};

// rules: STN-20
// expect: stone: assuming
int both_ends(std::vector<int>& v) { return v.empty() ? 0 : v.front() = v.back() = 7; }

// rules: STN-20
// expect: stone: assuming
int copy_first(std::vector<int>& v) {
  int a;
  int b;
  a = b = v.at(0);
  return a + b;
}

// Only simple assignments: a compound one inside a chain is rejected.
// rules: STN-20
// expect: not-stone: side effect inside expression: *=
int compound_chain(int a) {
  a += a *= 2;
  return a;
}

// Not in a condition: `if ((a = b))` reads as a comparison.
// rules: STN-20
// expect: not-stone: side effect inside expression: =
int in_condition(Board& b, int n) {
  if ((b.count = n)) return 1;
  return 0;
}

// An assignment inside an argument is not sequenced with the others.
// rules: STN-20
// expect: stone
int add(int x, int y) { return x + y; }
// rules: STN-20
// expect: not-stone: side effect inside expression: =
int in_argument(Board& b) { return add(b.count = 1, b.count); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Board::clear_first", [] {
       Board b{{5, 6, 7, 8}, 3};
       b.clear_first();
       return b.count == 0 && b.cells[0] == 0 ? 0 : 1;
     }},
    {"Board::set_count", [] {
       Board b{{}, 0};
       return b.set_count(4) == 4 && b.count == 4 ? 0 : 1;
     }},
    {"both_ends", [] {
       std::vector<int> v{1, 2, 3};
       return both_ends(v) == 7 && v.front() == 7 && v.back() == 7 ? 0 : 1;
     }},
    {"copy_first", [] {
       std::vector<int> v{3};
       return copy_first(v) == 6 ? 0 : 1;
     }})
#endif
