// STN-139: a lambda whose only writes through reference fields are to
// places without loans does not store what it captures by reference.

// std-trust: builtin

#include <memory>

struct Slot {
  const int* p;
  int n;
};

struct Ctx {
  std::unique_ptr<int>& o;
  // rules: STN-139
  // expect: stone: assuming
  void kill_reset() { o.reset(); }
};

struct Count {
  Slot& s;
  // rules: STN-139
  // expect: stone
  void bump() { s.n = s.n + 1; }
};

struct Keep {
  Slot& s;
  // rules: STN-139
  // expect: not-stone: which may be the same object
  void set(const int* x) { s.p = x; }
};

// rules: STN-139
// expect: stone: assuming
int reset_then_read(std::unique_ptr<int>& o, Ctx& s, const bool c) {
  return [&]() -> int {
    if (!o) return 0;
    if (c) s.kill_reset();
    return o ? *o : 0;
  }();
}

// rules: STN-139
// expect: stone
int counted(Slot& slot, Count& k) {
  int c = 1;
  int r = [&]() -> int {
    k.bump();
    return c;
  }();
  return r + slot.n;
}

// rules: STN-139
// expect: stone: assuming
int named_lambda(Ctx& s, const int c) {
  auto f = [&]() -> int {
    s.kill_reset();
    return c;
  };
  return f();
}

// A pointer field written through the reference: refused as before.
// rules: STN-139
// expect: not-stone: may store a loan of 'c'
const int* stored(Slot& slot, Keep& k) {
  int c = 1;
  [&]() { k.set(&c); }();
  return slot.p;
}
