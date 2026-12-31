// pork-args: --silver
// SLV-201: a writable observing pointer field `T *` (STN-172) is a pointer
// in C, as `const T *` is: null, or the address of an object of its own in
// an input; the value it is given in the function. A write through it is
// the write in C. An input whose writable field may point to the same
// object as another of its pointer or reference fields, or into the input
// itself, is not translated: the caller may lend one object twice there.
#include <cassert>

struct Slot {
  int* p;
};

// rules: SLV-201
// expect: silver
int read_local(int a) {
  Slot s{&a};
  return *s.p;
}

// rules: SLV-201
// expect: silver
int write_local(int a) {
  Slot s{&a};
  *s.p = 3;
  assert(a == 3);
  return a;
}

// rules: SLV-201
// expect: silver
void store(Slot& s) {
  if (s.p != nullptr) *s.p = 3;
}

// rules: SLV-201
// expect: silver
void store_then_read(Slot& s, int& x) {
  s.p = &x;
  *s.p = 4;
  assert(x == 4);
}

// A real overflow through the field.
// rules: SLV-201
// expect: stone: not silver (error): arithmetic overflow on signed +
int next_value(const Slot& s) {
  if (s.p == nullptr) return 0;
  return *s.p + 1;
}

struct Point {
  int x;
  int y;
};
struct Cursor {
  Point* at;
};

// rules: SLV-201
// expect: silver
int move_to(Cursor& c) {
  if (c.at == nullptr) return 0;
  c.at->x = 1;
  c.at->y = 2;
  return c.at->x;
}

struct Tally {
  int* hits;
  // rules: SLV-201
  // expect: silver
  void bump() {
    if (hits != nullptr && *hits < 1000) ++*hits;
  }
};

// The member function on *this.
// rules: SLV-201
// expect: silver
void bump_twice(Tally& t) {
  t.bump();
  t.bump();
}

// --- Not translated: the caller may lend one object twice ---

struct Pair {
  int* first;
  int* second;
};

// rules: SLV-201
// expect: stone: not silver (not supported yet): Silver does not handle the writable pointer member 'first' of 'p' when it may point to the same object as 'second'
int both(Pair& p) {
  if (p.first == nullptr || p.second == nullptr) return 0;
  *p.first = 1;
  *p.second = 2;
  return *p.first;
}

struct Inside {
  int value;
  int* p;
};

// rules: SLV-201
// expect: stone: not silver (not supported yet): Silver does not handle the writable pointer member 'p' of 's' when it may point into 's' itself
int through_self(Inside& s) {
  if (s.p == nullptr) return 0;
  *s.p = 5;
  return s.value;
}

// The field is not used: it stays a placeholder (SLV-117), and the
// function is proved.
// rules: SLV-201, SLV-117
// expect: silver
int value_only(const Inside& s) { return s.value; }
