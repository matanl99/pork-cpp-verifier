// pork-args: --allocation
// std-trust: builtin
// STN-271: std::unique_ptr's moves, operator[] and comparisons allocate
// nothing themselves. A move or an assignment runs the operations of the
// owned type and the deleter (`elements`): a destructor that allocates
// still makes the call allocate.
#include <memory>
#include <utility>

struct Tile {
  int side = 0;
};

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::unique_ptr<Tile> handed_on(std::unique_ptr<Tile> p) {
  std::unique_ptr<Tile> q(std::move(p));
  return q;
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
void taken_over(std::unique_ptr<Tile>& to, std::unique_ptr<Tile>& from) {
  to = std::move(from);
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
void emptied(std::unique_ptr<Tile>& p) {
  p = nullptr;
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
int first_slot(std::unique_ptr<int[]>& slots) {
  return slots[0];
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
bool unset(const std::unique_ptr<Tile>& p) {
  return p == nullptr;
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
bool shared_object(const std::unique_ptr<Tile>& a, const std::unique_ptr<Tile>& b) {
  return a == b || a != b;
}

// A destructor that allocates: moving into an owner that holds one runs it.
struct Logged {
  int code = 0;
  // rules: STN-270
  // expect: stone: assuming
  // expect-allocates: std::make_unique at
  ~Logged() {
    auto note = std::make_unique<int>(code);
    code = *note;
  }
};

// rules: STN-271
// expect: stone: assuming
// expect-allocates: std::make_unique at
void replaced(std::unique_ptr<Logged>& to, std::unique_ptr<Logged>& from) {
  to = std::move(from);
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: std::make_unique at
void cleared(std::unique_ptr<Logged>& p) {
  p.reset();
}
