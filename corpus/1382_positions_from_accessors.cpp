// std-trust: builtin
// STN-20, STN-21: an accessor on a non-const object counts as a read only
// when what is made from its result is read. A position made from it
// (std::next, std::prev, it + n, it - n) points into the same
// object and is followed to its own use: a call that writes through it is
// a side effect next to a read of the object.
#include <algorithm>
#include <iterator>
#include <vector>

// --- Rejected ---

// fill_n writes v[1] while the expression reads v[1]; the two calls are
// indeterminately sequenced.
// rules: STN-20
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::begin' modifies its arguments
int next_then_write(std::vector<int>& v) {
  return v[1] + static_cast<int>(std::fill_n(std::next(v.begin()), 1, 7) - v.begin());
}

// rules: STN-20
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::end' modifies its arguments
int end_minus_then_write(std::vector<int>& v) {
  return v[0] + static_cast<int>(std::fill_n(v.end() - 1, 1, 7) - v.begin());
}

// --- Still stone ---

// The position is only read.
// rules: STN-20, STN-21
// expect: stone: assuming
int count_after_first(std::vector<int>& v) {
  return v[0] + static_cast<int>(std::count(std::next(v.begin()), v.end(), 1));
}

// rules: STN-20, STN-21
// expect: stone: assuming
int second_plus_first(std::vector<int>& v) { return *std::next(v.begin()) + v[0]; }

// rules: STN-20, STN-21
// expect: stone: assuming
bool found(std::vector<int>& v, int x) { return std::find(std::next(v.begin()), v.end(), x) != v.end(); }

// A statement that writes through the positions: the loan model follows
// the writes.
// rules: STN-21, STN-77
// expect: stone: assuming
void fill_tail(std::vector<int>& v) { std::fill(std::next(v.begin()), std::prev(v.end()), 7); }
