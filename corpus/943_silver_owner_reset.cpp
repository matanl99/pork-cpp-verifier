// pork-args: --silver
//
// SLV-75: a class (not only a class template specialization) whose single
// owned arithmetic value has a direct destructor is translated once its
// STN-106 method proof holds, also when it does not follow the original
// fixed protocol: a defaulted default constructor with a null member
// initializer, and methods that delete and replace the value.

#include <utility>
#include <pork/annotations.hpp>

class Cell {
 public:
  // rules: SLV-75
  // expect: silver
  Cell() = default;
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Cell(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Cell() { delete p_; }
  Cell(const Cell&) = delete;
  Cell& operator=(const Cell&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Cell(Cell&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  Cell& operator=(Cell&& o) noexcept {
    if (this != &o) {
      delete p_;
      p_ = std::exchange(o.p_, nullptr);
    }
    return *this;
  }
  // rules: SLV-75
  // expect: silver
  bool has_value() const { return p_ != nullptr; }
  // rules: SLV-75
  // expect: silver: requires non-empty 'this->p_'
  int value() const {
    PORK_PRE(has_value());
    return *p_;
  }
  // rules: SLV-75
  // expect: silver: assuming operator delete
  void reset() {
    delete p_;
    p_ = nullptr;
  }
  // rules: SLV-75
  // expect: silver: assuming operator delete
  void reset_to(int v) {
    int* next = new int(v);
    delete p_;
    p_ = next;
  }

 private:
  int* p_ = nullptr;
};

// rules: SLV-75
// expect: silver: assuming operator delete
int default_is_empty() {
  PORK_POST(int r, r == 0);
  Cell c;
  return c.has_value() ? 1 : 0;
}

// rules: SLV-75
// expect: silver: assuming operator delete
int reset_is_empty(int x) {
  PORK_POST(int r, r == 0);
  Cell c(x);
  c.reset();
  return c.has_value() ? 1 : 0;
}

// rules: SLV-75
// expect: stone: not silver: postcondition of 'reset_is_full'
int reset_is_full(int x) {
  PORK_POST(int r, r == 1);
  Cell c(x);
  c.reset();
  return c.has_value() ? 1 : 0;
}

// rules: SLV-75
// expect: silver: assuming operator delete
int replaced(int x) {
  PORK_POST(int r, r == x);
  Cell c(1);
  c.reset_to(x);
  return c.value();
}

// rules: SLV-75
// expect: stone: not silver: postcondition of 'replaced_wrong'
int replaced_wrong(int x) {
  PORK_POST(int r, r == 1);
  Cell c(1);
  c.reset_to(x);
  return c.value();
}

// rules: SLV-75
// expect: stone: not silver: division by zero
int divided(int x) {
  Cell c(x);
  return 100 / c.value();
}

// A destructor that tests the pointer before deleting it is the same
// destructor (deleting a null pointer does nothing).
class Tested {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Tested(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Tested() {
    // expect-warning: the condition has no effect
    if (p_ != nullptr) delete p_;
  }
  Tested(const Tested&) = delete;
  Tested& operator=(const Tested&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Tested(Tested&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  Tested& operator=(Tested&& o) noexcept {
    if (this != &o) {
      delete p_;
      p_ = std::exchange(o.p_, nullptr);
    }
    return *this;
  }
  // rules: SLV-75
  // expect: silver: requires non-empty 'this->p_'
  int value() const {
    PORK_PRE(p_ != nullptr);
    return *p_;
  }

 private:
  int* p_;
};

// rules: SLV-75
// expect: silver: assuming operator delete
int tested_moved(int x) {
  PORK_POST(int r, r == x);
  Tested a(x);
  Tested b(std::move(a));
  return b.value();
}

// A move assignment and a swap written with std::swap, and a move
// assignment through a local that takes over the source (no self test):
// translated as written, also for a self move.
class Swapped {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Swapped(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Swapped() { delete p_; }
  Swapped(const Swapped&) = delete;
  Swapped& operator=(const Swapped&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Swapped(Swapped&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver: assuming std::swap
  Swapped& operator=(Swapped&& o) noexcept {
    std::swap(p_, o.p_);
    return *this;
  }
  // rules: SLV-75
  // expect: silver: assuming std::swap
  void swap(Swapped& o) noexcept { std::swap(p_, o.p_); }
  // rules: SLV-75
  // expect: silver: requires non-empty 'this->p_'
  int value() const {
    PORK_PRE(p_ != nullptr);
    return *p_;
  }

 private:
  int* p_;
};

class Taken {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Taken(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Taken() { delete p_; }
  Taken(const Taken&) = delete;
  Taken& operator=(const Taken&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Taken(Taken&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete, std::exchange; requires non-empty 'o.p_'
  Taken& operator=(Taken&& o) noexcept {
    int* t = std::exchange(o.p_, nullptr);
    delete p_;
    p_ = t;
    return *this;
  }
  // rules: SLV-75
  // expect: silver: requires non-empty 'this->p_'
  int value() const {
    PORK_PRE(p_ != nullptr);
    return *p_;
  }

 private:
  int* p_;
};

// rules: SLV-75
// expect: silver: assuming operator delete, operator new, std::swap
int swapped(int x, int y) {
  PORK_POST(int r, r == y);
  Swapped a(x);
  Swapped b(y);
  a.swap(b);
  return a.value();
}

// rules: SLV-75
// expect: stone: not silver: postcondition of 'swapped_wrong'
int swapped_wrong(int x, int y) {
  PORK_POST(int r, r == x);
  Swapped a(x);
  Swapped b(y);
  a = std::move(b);
  return a.value();
}

// rules: SLV-75
// expect: silver: assuming operator delete, operator new, std::exchange
int taken(int x, int y) {
  PORK_POST(int r, r == y);
  Taken a(x);
  Taken b(y);
  a = std::move(b);
  return a.value();
}

// rules: SLV-75
// expect: silver: assuming operator delete, operator new, std::exchange
int taken_self(int x) {
  PORK_POST(int r, r == x);
  Taken a(x);
  a = std::move(a);
  return a.value();
}

// rules: SLV-75
// expect: stone: not silver: postcondition of 'taken_wrong'
int taken_wrong(int x, int y) {
  PORK_POST(int r, r == x);
  Taken a(x);
  Taken b(y);
  a = std::move(b);
  return a.value();
}

// A factory: the returned prvalue `Made(v)` is the result object, not a
// temporary (guaranteed copy elision).
class Made {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Made(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Made() { delete p_; }
  Made(const Made&) = delete;
  Made& operator=(const Made&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Made(Made&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver: requires non-empty 'this->p_'
  int value() const {
    PORK_PRE(p_ != nullptr);
    return *p_;
  }
  // rules: SLV-77
  // expect: silver: assuming operator delete, operator new
  static Made make(int v) { return Made(v); }

 private:
  int* p_;
};

// rules: SLV-77
// expect: silver: assuming operator delete, operator new
int made(int x) {
  PORK_POST(int r, r == x);
  Made m = Made::make(x);
  return m.value();
}

// rules: SLV-77
// expect: stone: not silver: postcondition of 'made_wrong'
int made_wrong(int x) {
  PORK_POST(int r, r == 0);
  Made m = Made::make(x);
  return m.value();
}

// A const reference into the owned value borrows it: the caller's loans
// follow it as for std::unique_ptr.
class Viewed {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Viewed(int v) : p_(new int(v)) {}
  // rules: SLV-75
  // expect: silver: assuming operator delete
  ~Viewed() { delete p_; }
  Viewed(const Viewed&) = delete;
  Viewed& operator=(const Viewed&) = delete;
  // rules: SLV-75
  // expect: silver: assuming operator delete
  void reset() {
    delete p_;
    p_ = nullptr;
  }
  // rules: STN-106, SLV-75
  // expect: silver: requires non-empty 'this->p_'
  const int& operator*() const {
    PORK_PRE(p_ != nullptr);
    return *p_;
  }

 private:
  int* p_;
};

// rules: STN-106, SLV-75
// expect: silver: assuming operator delete, operator new
int viewed(int x) {
  PORK_POST(int r, r == x);
  Viewed v(x);
  return *v;
}

// rules: STN-106
// expect: not-stone: loans: changes 'v.p_' while 'r' borrows 'v.p_[*]'
int viewed_stale(int x) {
  Viewed v(x);
  const int& r = *v;
  v.reset();
  return r;
}
