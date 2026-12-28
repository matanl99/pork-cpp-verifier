// STN-17, STN-260: an array field filled by a counting loop through an out
// pointer, or in a local struct, counts as that field written.
#include <stddef.h>

#define CAP 4
struct buf {
  int data[CAP];
  size_t n;
};

// rules: STN-17, STN-260
// expect: stone: requires non-null 'b'
void buf_init(struct buf *b) {
  for (size_t i = 0; i < CAP; ++i) b->data[i] = 0;
  b->n = 0;
}

// rules: STN-17, STN-260
// expect: stone
int use(void) {
  struct buf b;
  buf_init(&b);
  return (int)b.n + b.data[CAP - 1];
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'b'
void star_init(struct buf *b) {
  for (size_t i = 0; i < CAP; ++i) (*b).data[i] = (int)i;
  (*b).n = 0;
}

// rules: STN-17, STN-260
// expect: stone
int use_star(void) {
  struct buf b;
  star_init(&b);
  return b.data[1];
}

// rules: STN-17, STN-260
// expect: stone
int local(void) {
  struct buf b;
  for (size_t i = 0; i < CAP; ++i) b.data[i] = 1;
  b.n = 2;
  return b.data[3] + (int)b.n;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'b'
void short_init(struct buf *b) {
  for (size_t i = 0; i < CAP - 1; ++i) b->data[i] = 0;
  b->n = 0;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'b' without initializer is passed to 'short_init', which writes single elements of 'b->data' (only a loop that fills it counts)
int use_short(void) {
  struct buf b;
  short_init(&b);
  return (int)b.n;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'b'
void read_first(struct buf *b) {
  b->n = (size_t)b->data[0];
  for (size_t i = 0; i < CAP; ++i) b->data[i] = 0;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'b' without initializer is passed to 'read_first', which reads 'b->data' before writing it
int use_read_first(void) {
  struct buf b;
  read_first(&b);
  return (int)b.n;
}

// rules: STN-17, STN-260
// expect: stone: requires non-null 'b'
void from_itself(struct buf *b) {
  for (size_t i = 0; i < CAP; ++i) b->data[i] = b->data[0];
  b->n = 0;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'b' without initializer is passed to 'from_itself', which reads 'b->data' before writing it
int use_from_itself(void) {
  struct buf b;
  from_itself(&b);
  return (int)b.n;
}

// rules: STN-17, STN-260
// expect: not-stone: local variable 'b' is not initialized: the function writes single elements of 'b.data' (only a loop that fills it counts)
int local_part(void) {
  struct buf b;
  for (size_t i = 0; i < 2; ++i) b.data[i] = 1;
  b.n = 2;
  return b.data[3];
}
