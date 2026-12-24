// pork-args: --silver
//
// SLV-23: a std::optional inside an element of a std::array is a path, as
// inside an element of a std::vector: assignment, reset and emplace on it
// are modelled. emplace(v) with a value of the type gives the value, as
// o = v. The index is still checked, and so is an access without a value.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <optional>
#include <pork/annotations.hpp>
#include <vector>

namespace opt_elem {

struct Mark {
  int x{0};
  int y{0};
};

struct Piece {
  Mark at{};
  std::optional<Mark> goal;
};

struct Board {
  std::array<Piece, 4> pieces{};
};

struct Row {
  std::vector<Piece> pieces;
};

// rules: SLV-23
// expect: silver
Mark same(Mark m) { return m; }

// rules: SLV-23
// expect: silver: assuming std::array
void set_goal(Board& b, std::size_t i, Mark m) {
  if (i < 4) b.pieces[i].goal = m;
}

// rules: SLV-23
// expect: silver: assuming std::array
void set_goal_from_call(Board& b, std::size_t i, Mark m) {
  if (i < b.pieces.size()) b.pieces[i].goal = same(m);
}

// rules: SLV-23
// expect: silver: assuming std::array
void clear_goal(Board& b, std::size_t i) {
  if (i < 4) b.pieces[i].goal.reset();
}

// rules: SLV-23
// expect: silver: assuming std::array
void drop_goal(Board& b, std::size_t i) {
  if (i < 4) b.pieces[i].goal = std::nullopt;
}

// rules: SLV-23
// expect: silver: assuming std::array
int place(Board& b, std::size_t i, Mark m) {
  PORK_PRE(m.x >= 0 && m.x <= 100);
  PORK_POST(int r, r == m.x + 1);
  if (i >= 4) return m.x + 1;
  b.pieces[i].goal.emplace(m);
  return (*b.pieces[i].goal).x + 1;
}

// rules: SLV-23
// expect: silver: assuming std::optional::emplace
int place_one(Piece& p, Mark m) {
  PORK_PRE(m.x >= 0 && m.x <= 100);
  PORK_POST(int r, r == m.x + 2);
  return p.goal.emplace(m).x + 2;
}

// rules: SLV-23
// expect: silver: assuming std::optional::emplace
void set_goal_in_row(Row& r, std::size_t i, Mark m) {
  if (i < r.pieces.size()) r.pieces[i].goal.emplace(m);
}

// The index is checked as before.
// rules: SLV-23
// expect: stone: not silver: precondition of 'std::array::operator[]'
void set_goal_anywhere(Board& b, std::size_t i, Mark m) { b.pieces[i].goal = m; }

// Reading a goal that may be empty is rejected before Silver, as elsewhere.
// rules: STN-89
// expect: not-stone: loans: dereferences 'b.pieces[*].goal', which may be empty
int read_cleared(Board& b) {
  b.pieces[0].goal.reset();
  return (*b.pieces[0].goal).x;
}

// The object is evaluated once, before the write: the index reads what
// the write changes. C++ gives 7 (the new value of a[0]).
// rules: SLV-23
// expect: silver: assuming std::array
int index_reads_the_target() {
  PORK_POST(int r, r == 7);
  std::array<std::optional<int>, 2> a{};
  a[1] = 5;
  return a[a[0].has_value() ? 1 : 0].emplace(7);
}

// rules: SLV-23
// expect: stone: not silver: postcondition of 'opt_elem::index_reads_the_target_wrong'
int index_reads_the_target_wrong() {
  PORK_POST(int r, r == 5);
  std::array<std::optional<int>, 2> a{};
  a[1] = 5;
  return a[a[0].has_value() ? 1 : 0].emplace(7);
}

// With the result unused the index is still read once: 0, never 3.
// rules: SLV-23
// expect: silver: assuming std::array
int index_read_once() {
  std::array<std::optional<int>, 2> a{};
  a[a[0].has_value() ? 3 : 0].emplace(7);
  return 1;
}

// rules: SLV-23
// expect: silver: assuming std::array
int assign_reads_the_target() {
  PORK_POST(int r, r == 7);
  std::array<std::optional<int>, 2> a{};
  a[1] = 5;
  a[a[0].has_value() ? 1 : 0] = 7;
  return a[0].value_or(0);
}

}  // namespace opt_elem
