// STN-39, STN-89: a step on a std iterator pointer, with an offset that is
// not the constant 0, is checked for null as a dereference is: `nullptr +
// n` is undefined for n != 0 ([expr.add]/4). begin() and end() of a
// std::array<T, 0> are the same position, which no step may leave.
// std-trust: builtin
#include <array>

using Cursor = std::array<int, 4>::iterator;

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
int bump_unset() {
  Cursor c{};
  ++c;
  return 0;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
int jump_unset() {
  Cursor c = nullptr;
  c += 3;
  return 0;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
bool ahead_of_unset() {
  Cursor c{};
  Cursor d = c + 1;
  return d == c;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
int back_from_unset() {
  Cursor c{};
  --c;
  return 0;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
int bump_empty(std::array<int, 0>& none) {
  auto c = none.begin();
  ++c;
  return 0;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
int jump_empty(std::array<int, 0>& none) {
  auto c = none.begin();
  c += 3;
  return 0;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: steps 'c', which may be null
int back_from_empty_end(std::array<int, 0>& none) {
  auto c = none.end();
  --c;
  return 0;
}

// A stepped parameter is required non-null; the caller is checked.
// rules: STN-39, STN-89
// expect: stone: requires non-null 'c'
int skip_one(Cursor c) {
  ++c;
  return 0;
}

// rules: STN-39, STN-89
// expect: not-stone: loans: passes the argument, which may be null or one past the end, to 'skip_one'
int skip_unset() { return skip_one(Cursor{}); }

// rules: STN-39, STN-89
// expect: not-stone: loans: passes the argument, which may be null or one past the end, to 'skip_one'
int skip_empty(std::array<int, 0>& none) { return skip_one(none.begin()); }

// rules: STN-39, STN-89
// expect: stone: assuming
int skip_full(std::array<int, 4>& four) { return skip_one(four.begin()); }

// Steps of 0, a test first, and loops that stop at the end stay Stone.
// rules: STN-39, STN-89
// expect: stone
bool stay_unset() {
  Cursor c{};
  Cursor d = c + 0;
  c -= 0;
  return d == c;
}

// rules: STN-39, STN-89
// expect: stone
int bump_if_set(Cursor c) {
  if (c != nullptr) ++c;
  return 0;
}

// rules: STN-39, STN-89
// expect: stone: assuming
int walk_empty(std::array<int, 0>& none) {
  int seen = 0;
  for (auto c = none.begin(); c != none.end(); ++c) seen += *c;
  return seen;
}

// rules: STN-39, STN-89
// expect: stone: assuming
int walk_empty_range(std::array<int, 0>& none) {
  int seen = 0;
  for (int v : none) seen += v;
  return seen;
}

// rules: STN-39, STN-89
// expect: stone: assuming
int last_of_four(std::array<int, 4>& four) {
  auto c = four.end();
  --c;
  return *c;
}
