// STN-20, STN-21: a side effect that nothing else in the expression can see.
// A local number that nothing borrows may change next to a call with a side
// effect when its name stands only there (`out << n++`): the call gets a
// copy at most. Accessors (begin, end, operator[], top) as arguments of the
// outermost call need no right of their own: they change nothing, and the
// outermost call starts after all of them. The loan model still sees what
// the outermost call writes.
// std-trust: builtin

#include <iostream>
#include <utility>
#include <stdexcept>
#include <string>
#include <vector>

// rules: STN-20
// expect: stone: assuming output std::cout
void number_lines(int count) {
  int line = 1;
  for (int k = 0; k < count; ++k) std::cout << line++ << '\n';
}

// rules: STN-20
// expect: stone: assuming output std::cout
int countdown_shown(int from) {
  while (from > 0) std::cout << --from << ' ';
  return from;
}

// The handler reads the counter: whether the store happened before the
// call threw is not known.
// rules: STN-20
// expect: not-stone: inside a try block
int shown_before_throw(int start) {
  int seen = start;
  try {
    std::cout << seen++ << '\n';
  } catch (const std::exception&) {
    return seen;
  }
  return seen;
}

// The name stands twice in the expression.
// rules: STN-20
// expect: not-stone: also occurs elsewhere
void twice(int n) { std::cout << n++ << n << '\n'; }

// rules: STN-21
// expect: stone: assuming
void append_all(std::vector<int>& into, std::vector<int>& from) {
  into.insert(into.end(), from.begin(), from.end());
}

// rules: STN-21
// expect: stone: assuming
std::vector<int> joined(std::vector<int> first, std::vector<int> second) {
  first.insert(first.end(), second.begin(), second.end());
  return first;
}

// rules: STN-21
// expect: stone: assuming
std::vector<int> swapped_heads(std::vector<int> left, std::vector<int> right) {
  if (left.empty() || right.empty()) return left;
  std::swap(left.front(), right.front());
  return left;
}

// The first and the last element of one vector may be the same element (a
// std::string: a swap with itself is not defined for it).
// rules: STN-21
// expect: not-stone: loans
void swap_ends(std::vector<std::string>& v) { std::swap(v.front(), v.back()); }

// A range of the vector itself inserted into it: the accessors are no
// side effect, but the loan model sees the insertion while they borrow it.
// rules: STN-21
// expect: not-stone: loans
void append_self(std::vector<int>& v) { v.insert(v.end(), v.begin(), v.end()); }

// A second call with a side effect next to the accessors: as before.
// rules: STN-21
// expect: not-stone: side effect inside expression
void append_and_grow(std::vector<int>& into, std::vector<int>& from) {
  into.insert(into.end(), from.begin(), (from.push_back(1), from.end()));
}

// A write inside the expression next to the accessors: as before.
// rules: STN-21
// expect: not-stone: side effect inside expression
void append_counted(std::vector<int>& into, std::vector<int>& from, int k) {
  into.insert(into.begin() + k++, from.begin(), from.end());
}
