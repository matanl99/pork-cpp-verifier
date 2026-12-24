// An owner (STN-106) moved into a value parameter or a field of a new
// object: an owning field borrows only what its pointee borrows, so the
// new object holds no loan and the move is the only side effect.

#include <utility>

class Owner {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: STN-106
  // expect: stone
  bool has_value() const { return p_ != nullptr; }
  // rules: STN-106
  // expect: stone: assuming operator delete
  static int take(Owner a) { return a.has_value() ? 1 : 0; }
  // rules: STN-106
  // expect: stone: assuming operator delete
  static int take_two(Owner a, Owner b) { return (a.has_value() ? 1 : 0) + (b.has_value() ? 1 : 0); }

 private:
  int* p_;
};

struct Holder {
  Owner owner;
};

// rules: STN-106, STN-109
// expect: stone: assuming
int into_parameter(int x) {
  Owner a(x);
  return Owner::take(std::move(a));
}

// rules: STN-106, STN-109
// expect: stone: assuming
int into_two_parameters(int x) {
  Owner a(x);
  Owner b(x);
  return Owner::take_two(std::move(a), std::move(b));
}

// rules: STN-106
// expect: stone: assuming
int into_field(int x) {
  Owner a(x);
  Holder h{std::move(a)};
  return h.owner.has_value() ? 1 : 0;
}

// rules: STN-57
// expect: not-stone: 'a' is used in the same expression as std::move(a)
int source_read_too(int x) {
  Owner a(x);
  return Owner::take(std::move(a)) + (a.has_value() ? 1 : 0);
}

// rules: STN-57
// expect: not-stone: 'a' is used in the same expression as std::move(a)
int moved_twice(int x) {
  Owner a(x);
  return Owner::take_two(std::move(a), std::move(a));
}
