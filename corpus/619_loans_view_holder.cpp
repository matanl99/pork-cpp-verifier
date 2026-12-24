// STN-193: an object outside the function whose fields are only scalars and
// views owns no storage. A view taken from one of its views borrows what the
// view points at, so writing the object or its other fields frees nothing
// the view reaches. An object that owns storage keeps the rule of STN-62.
// std-trust: builtin
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

struct Tape {
  std::span<const unsigned char> cells;
  std::size_t head = 0;
};

// rules: STN-193
// expect: stone: assuming
std::span<const unsigned char> advance(Tape& t, std::size_t step) {
  auto run = t.cells.subspan(t.head, step);
  t.head += step;
  return run;
}

// rules: STN-193
// expect: stone: assuming
std::span<const unsigned char> advance_via_copy(Tape& t, std::size_t step) {
  const std::span<const unsigned char> all = t.cells;
  auto run = all.last(step);
  t.head = 0;
  return run;
}

// The view itself is replaced; what it pointed at is untouched.
// rules: STN-193
// expect: stone: assuming
std::span<const unsigned char> rewind_to(Tape& t, std::span<const unsigned char> fresh) {
  auto old = t.cells.first(1);
  t.cells = fresh;
  t.head = 0;
  return old;
}

struct Lexeme {
  std::string_view rest;
  int seen = 0;
  // rules: STN-193
  // expect: stone: assuming
  std::string_view chop(std::size_t k) {
    std::string_view front = rest.substr(0, k);
    rest.remove_prefix(k);
    ++seen;
    return front;
  }
};

// rules: STN-193
// expect: stone: assuming
std::string_view chop_twice(Lexeme& x) {
  std::string_view a = x.chop(1);
  std::string_view b = x.chop(1);
  return a.size() < b.size() ? a : b;
}

struct Pair {
  Tape left;
  Tape right;
};

// Nested holders of views.
// rules: STN-193
// expect: stone: assuming
std::span<const unsigned char> swap_heads(Pair& p) {
  auto keep = p.left.cells.first(1);
  p.right.head = p.left.head;
  p.left.head = 0;
  return keep;
}

struct Spool {
  std::span<const unsigned char> cells;
  std::vector<unsigned char> scratch;
  std::size_t head = 0;
};

// An owning member: the view may point into it, so the rule of STN-62 stays.
// rules: STN-62
// expect: not-stone: loans: changes 'sp.scratch' while 'run' borrows 'what 'sp' holds[*]' and is used later (changed at line 90, used at line 91)
std::span<const unsigned char> grow_scratch(Spool& sp) {
  auto run = sp.cells.first(1);
  sp.scratch.push_back(7);
  return run;
}

// Another object may own what the view points at.
// rules: STN-62
// expect: not-stone: loans: changes 'store' while 'run' borrows 'what 't' holds[*]' and is used later (changed at line 99, used at line 100)
int refill(Tape& t, std::vector<unsigned char>& store) {
  auto run = t.cells.first(1);
  store.push_back(1);
  return static_cast<int>(run.size());
}

struct Cursor {
  std::string_view text;
  std::size_t pos = 0;
};

// A recursive call can update the position without emptying an owner.
// rules: STN-193
// expect: stone: assuming
bool parse_children(Cursor& c, int depth) {
  while (c.pos < c.text.size()) {
    char ch = c.text[c.pos];
    ++c.pos;
    if (ch == '(') {
      if (!parse_children(c, depth + 1)) return false;
    } else if (ch == ')') {
      return true;
    }
  }
  return depth == 0;
}

// The input view might point into the very storage the parser grows.
struct Parser {
  std::vector<char> buffer;

  // rules: STN-62
  // expect: not-stone: loans: operands '*this' and 'characters viewed by c.text'
  void parse(Cursor& c) {
    if (c.pos == c.text.size()) return;
    buffer.push_back(c.text[c.pos]);
    ++c.pos;
    parse(c);
  }
};
