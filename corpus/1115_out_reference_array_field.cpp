// STN-17: an array field of scalars in a struct of C++, filled by a
// counting loop through a T& out parameter, an out pointer or in a local.
#include <cstddef>

struct Buf {
  int data[4];
  std::size_t n;
};

// rules: STN-17
// expect: stone
void init(Buf& b) {
  for (std::size_t i = 0; i < 4; ++i) b.data[i] = 0;
  b.n = 0;
}

// rules: STN-17
// expect: stone
int use() {
  Buf b;
  init(b);
  return static_cast<int>(b.n) + b.data[3];
}

// rules: STN-17
// expect: stone: requires non-null 'b'
void init_pointer(Buf* b) {
  for (std::size_t i = 0; i < 4; ++i) b->data[i] = 0;
  b->n = 0;
}

// rules: STN-17
// expect: stone
int use_pointer() {
  Buf b;
  init_pointer(&b);
  return b.data[2];
}

// rules: STN-17
// expect: stone
int copied() {
  Buf b;
  for (std::size_t i = 0; i < 4; ++i) b.data[i] = 1;
  b.n = 2;
  Buf c = b;
  return c.data[1];
}

// rules: STN-17
// expect: not-stone: local variable 'b' is not initialized: the function reads 'b' before writing it
int copied_early() {
  Buf b;
  b.n = 2;
  Buf c = b;
  return c.data[1];
}

// rules: STN-17
// expect: stone
void part(Buf& b) {
  for (std::size_t i = 0; i < 3; ++i) b.data[i] = 0;
  b.n = 0;
}

// rules: STN-17
// expect: not-stone: local variable 'b' without initializer is passed to 'part', which writes single elements of 'b.data' (only a loop that fills it counts)
int use_part() {
  Buf b;
  part(b);
  return static_cast<int>(b.n);
}
