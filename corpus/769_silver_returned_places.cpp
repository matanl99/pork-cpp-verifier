// pork-args: --silver
// std-trust: builtin
//
// SLV-163: a function that returns `T&` to a place in *this or behind a
// `T&` parameter returns the place; callers read and write the object.

#include <array>
#include <cstddef>
#include <pork/annotations.hpp>

struct Tiles {
  std::array<int, 4> cells{};
  // rules: SLV-163, STN-76
  // expect: silver: assuming std::array
  int& operator[](std::size_t i) {
    PORK_PRE(i < 4);
    return cells[i];
  }
  // rules: SLV-163, STN-76
  // expect: silver: assuming std::array
  int& last() { return (*this)[3]; }
};

struct Sheet {
  Tiles rows[2];
  // rules: SLV-163, STN-76
  // expect: silver: assuming std::array
  int& at(std::size_t r, std::size_t c) {
    PORK_PRE(r < 2 && c < 4);
    return rows[r][c];
  }
};

// rules: SLV-163
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-163, STN-10
// expect: silver: assuming std::array
int& slot(std::array<int, 3>& a, std::size_t i) {
  PORK_PRE(i < 3);
  return a[i];
}

// rules: SLV-163
// expect: silver: assuming std::array
int written_through_subscript() {
  Tiles t;
  t[1] = 5;
  ++t[1];
  return expect_value(t.cells[1], 6);
}

// rules: SLV-163
// expect: stone: not silver: precondition of 'expect_value'
int write_missed() {
  Tiles t;
  t[1] = 5;
  return expect_value(t.cells[1], 0);
}

// rules: SLV-163
// expect: silver: assuming std::array
int written_through_local_reference() {
  Tiles t;
  int& r = t.last();
  r = 9;
  return expect_value(t.cells[3], 9);
}

// rules: SLV-163
// expect: stone: not silver: precondition of 'expect_value'
int nested_place() {
  Sheet s{};
  s.at(1, 2) = 8;
  return expect_value(s.rows[0].cells[2], 8);
}

// rules: SLV-163, STN-10
// expect: silver: assuming std::array
int through_parameter() {
  std::array<int, 3> a{};
  slot(a, 2) = 4;
  return expect_value(a[2], 4);
}

// rules: SLV-163, STN-10
// expect: stone: not silver
int out_of_range() {
  std::array<int, 3> a{};
  slot(a, 3) = 4;
  return a[0];
}
