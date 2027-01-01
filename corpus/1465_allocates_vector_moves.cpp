// pork-args: --allocation
// std-trust: builtin
// STN-271: std::vector's move constructor takes the source's storage
// ([vector.cons]), and its move assignment does too when the allocator is
// std::allocator, which propagates ([container.alloc.reqmts]): neither
// allocates. The move assignment destroys the target's old elements
// (`destroys`), so an element destructor that allocates still counts. A
// copy, and a move assignment with another allocator, may allocate.
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

// The implicit move at the return.
// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::vector<int> handed_back() {
  std::vector<int> cells;
  return cells;
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::size_t moved_in(std::vector<int> cells) {
  std::vector<int> kept = std::move(cells);
  return kept.size();
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::size_t moved_over(std::vector<int> cells) {
  std::vector<int> kept;
  kept = std::move(cells);
  return kept.size();
}

// rules: STN-271
// expect: stone: assuming
// expect-allocates: std::vector::vector(const std::vector<int> &) at
std::size_t copied(const std::vector<int>& cells) {
  std::vector<int> kept = cells;
  return kept.size();
}

// An allocator of the program.
template <class T> struct Pool {
  using value_type = T;
  Pool() = default;
  template <class U> Pool(const Pool<U>&) {}
  // Not instantiated here: no verdict.
  T* allocate(std::size_t n) { return std::allocator<T>{}.allocate(n); }
  // rules: STN-270
  // expect: stone: assuming
  // expect-allocates: std::allocator::deallocate at
  void deallocate(T* p, std::size_t n) { std::allocator<T>{}.deallocate(p, n); }
  bool operator==(const Pool&) const { return true; }
};

// rules: STN-271
// expect: stone: assuming
// expect-allocates: std::vector::operator= at
std::size_t pooled(std::vector<int, Pool<int>> cells) {
  std::vector<int, Pool<int>> kept;
  kept = std::move(cells);
  return kept.size();
}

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
std::size_t logged_over(std::vector<Logged> items) {
  std::vector<Logged> kept;
  kept = std::move(items);
  return kept.size();
}
