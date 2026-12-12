// pork-args: --silver
//
// SLV-118: a std::shared_ptr member is a placeholder. Functions that read
// or write the other members can be proved; nothing that may drop a
// reference (and run a destructor or deleter) is translated.

// std-trust: builtin
#include <memory>
#include <utility>
#include <vector>

struct Style {
  int weight;
};

class Glyph {
 public:
  // rules: SLV-118
  // expect: silver: assuming type std::shared_ptr
  int code() const { return code_; }

  // rules: SLV-118
  // expect: silver: assuming type std::shared_ptr
  void set_code(int c) { code_ = c; }

  // rules: SLV-118
  // expect: stone: not silver: division by zero
  int per() const { return 100 / code_; }

  // The member itself, also a null test: not translated.
  // rules: SLV-118
  // expect: stone: not silver: cannot translate to C
  bool styled() const { return style_ != nullptr; }

 private:
  std::shared_ptr<Style> style_;
  int code_ = 0;
};

struct Cell {
  Glyph glyph;
  int width = 1;

  // rules: SLV-118
  // expect: silver: assuming type std::shared_ptr
  bool wide() const { return width > 1; }

  // Assigning the whole object drops the old reference.
  // rules: SLV-118
  // expect: stone: not silver: cannot translate to C: assignment to an object of type holding a std::shared_ptr (not translated yet)
  void reset() { *this = Cell{}; }
};

// rules: SLV-118
// expect: silver: assuming std::vector size <= 16
int wide_count(const std::vector<Cell>& row) {
  int n = 0;
  for (const Cell& c : row)
    if (c.wide()) ++n;
  return n;
}

// An accessor on a container that can change: nothing is dropped.
// rules: SLV-118
// expect: silver: assuming std::vector size <= 16
int first_width(std::vector<Cell>& row) { return row.empty() ? 0 : row[0].width; }

// A copy is destroyed at the end of the block.
// rules: SLV-118
// expect: stone: not silver: cannot translate to C: local variable 'c' of type holding a std::shared_ptr (not translated yet)
int copied_width(const std::vector<Cell>& row) {
  if (row.empty()) return 0;
  Cell c = row[0];
  return c.width;
}

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: parameter by value of type holding a std::shared_ptr (not translated yet)
int by_value(Cell c) { return c.width; }

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: return value of type holding a std::shared_ptr (not translated yet)
Cell blank() { return Cell{}; }

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: call to 'std::vector<Cell>::pop_back' on an object of type holding a std::shared_ptr (not translated yet)
void drop_last(std::vector<Cell>& row) {
  if (!row.empty()) row.pop_back();
}

// rules: SLV-118
// expect: stone: not silver: cannot translate to C: call to 'std::swap' with an object of type holding a std::shared_ptr (not translated yet)
void exchange(Cell& a, Cell& b) { std::swap(a, b); }

// A function of the program that drops one is found when it is translated.
// rules: SLV-118
// expect: stone: not silver: cannot translate 'Cell::reset' to C
void wipe(Cell& c) { c.reset(); }
