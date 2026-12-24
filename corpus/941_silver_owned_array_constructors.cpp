// pork-args: --silver
//
// SLV-44: owned arrays and std::array of a class whose constructor takes an
// argument, filled one element at a time: by a constructor per element in
// the member initializer, by a loop in the constructor body, or by a
// helper with a loop whose result initialises the member. Each element is
// constructed before it is read.

// std-trust: builtin
#include <array>
#include <cstddef>

namespace owned_array_ctors {

struct Cell {
  int v;
  // rules: SLV-39
  // expect: silver
  explicit Cell(int x) : v(x) {}
  // rules: SLV-39
  // expect: silver
  Cell() : v(0) {}
};

struct Pair {
  Cell c[2];
  // rules: SLV-44
  // expect: silver
  Pair() : c{Cell(1), Cell(2)} {}
  // rules: SLV-44
  // expect: silver
  int first() const { return c[0].v; }
};

struct Row {
  Cell c[8];
  // rules: SLV-44
  // expect: silver
  Row() {
    for (std::size_t i = 0; i < 8; ++i) c[i] = Cell(static_cast<int>(i));
  }
  // rules: SLV-44
  // expect: silver
  int at(std::size_t i) const {
    if (i >= 8) return 0;
    return c[i].v;
  }
};

// rules: SLV-44
// expect: silver: assuming std::array
std::array<Cell, 8> make_row() {
  std::array<Cell, 8> r;
  for (std::size_t i = 0; i < r.size(); ++i) r[i] = Cell(static_cast<int>(i) * 2);
  return r;
}

struct Table {
  std::array<Cell, 8> row;
  // rules: SLV-44
  // expect: silver: assuming std::array
  Table() : row(make_row()) {}
  // rules: SLV-44
  // expect: silver: assuming std::array
  int last() const { return row[7].v; }
};

// rules: SLV-44
// expect: silver
int use_pair() {
  Pair p;
  return p.first();
}

// rules: SLV-44
// expect: silver
int use_row(std::size_t i) {
  Row r;
  return r.at(i);
}

// rules: SLV-44
// expect: silver: assuming std::array
int use_table() {
  Table t;
  return t.last();
}

// An element past the end: an error.
// rules: SLV-44
// expect: stone: not silver (error): array index out of bounds
// expect[esbmc]: stone: not silver (error): array bounds violated: array upper bound at 941_silver_owned_array_constructors.cpp:96
int past_end() {
  Row r;
  int s = 0;
  for (std::size_t i = 0; i <= 8; ++i) s = r.c[i].v;
  return s;
}

}  // namespace owned_array_ctors
