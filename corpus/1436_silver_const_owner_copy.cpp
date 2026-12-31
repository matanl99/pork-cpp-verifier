// pork-args: --silver
// std-trust: builtin
//
// Copying a scalar through a const owner reads the value. A forwarding
// parameter alone does not guarantee that the argument is only read.

#include <functional>
#include <memory>
#include <utility>
#include <pork/annotations.hpp>

// rules: STN-70, STN-25, SLV-57
// expect: silver: assuming
bool independent(const std::unique_ptr<int>& a) {
  PORK_PRE(a != nullptr);
  PORK_POST(bool r, r);
  const int old = *a;
  auto b = std::make_unique<int>(*a);
  const int copied = *b;
  *b = old == 0 ? 1 : 0;
  return copied == old && *a == old && *b != old;
}

struct Box {
  std::unique_ptr<int> p;

  // rules: SLV-57
  // expect: silver: assuming
  explicit Box(int value) : p(std::make_unique<int>(value)) {}

  // rules: STN-70, STN-25, SLV-40, SLV-57
  // expect: silver: assuming
  Box(const Box& other) : p(std::make_unique<int>(*other.p)) {
    PORK_PRE(other.p != nullptr);
  }
};

// rules: SLV-40, SLV-57
// expect: silver: assuming
bool copy_box(int x) {
  PORK_POST(bool r, r);
  Box a(x);
  Box b(a);
  *a.p = x == 0 ? 1 : 0;
  return *b.p == x && *a.p != x;
}

// rules: SLV-57
// expect: stone: not silver: precondition of 'std::unique_ptr::operator*': get() != nullptr
int unchecked(const std::unique_ptr<int>& a) {
  auto b = std::make_unique<int>(*a);
  return *b;
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'a', which may be empty
int empty() {
  const std::unique_ptr<int> a(nullptr);
  auto b = std::make_unique<int>(*a);
  return *b;
}

struct Bump {
  // rules: STN-25
  // expect: silver
  explicit Bump(int& n) { n = 0; }
};

// rules: STN-70, STN-25
// expect: not-stone: writable access through a const std::unique_ptr<int>
void writes(const std::unique_ptr<int>& a) {
  if (a) {
    auto b = std::make_unique<Bump>(*a);
  }
}

// rules: STN-25
// expect: silver
template <class T> void change(T&& n) { n = 0; }

// rules: STN-70
// expect: not-stone: writable access through a const std::unique_ptr<int>
void forwarded(const std::unique_ptr<int>& a) {
  if (a) change(*a);
}

// std::forward itself reads the argument but gives the caller a reference.
// rules: STN-70
// expect: not-stone: writable access through a const std::unique_ptr<int>
void relay_write(const std::unique_ptr<int>& a) {
  if (a) std::forward<int&>(*a) = 0;
}

// rules: STN-70, STN-25, SLV-57
// expect: silver: assuming
bool guarded(const std::unique_ptr<unsigned>& a) {
  PORK_POST(bool r, r);
  if (!a) return true;
  auto b = std::make_unique<unsigned>(*a);
  return *b == *a;
}

// A fresh allocation can still hold a reference to the source.
// rules: STN-70, STN-25
// expect: not-stone: writable access through a const std::unique_ptr<int>
void retains_access(const std::unique_ptr<int>& a) {
  if (a) {
    auto b = std::make_unique<std::reference_wrapper<int>>(*a);
  }
}

struct Number {
  int value;
  // rules: STN-25
  // expect: silver
  operator int() { value = 0; return value; }
};

// Even when the result owns an int, converting the input can write to it.
// rules: STN-70, STN-25
// expect: not-stone: writable access through a const std::unique_ptr<Number>
void converts(const std::unique_ptr<Number>& a) {
  if (a) {
    auto b = std::make_unique<int>(*a);
  }
}
