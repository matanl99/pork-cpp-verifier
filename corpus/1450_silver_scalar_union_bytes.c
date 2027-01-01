// STN-268, SLV-254: in C a union may be read as another member (C11
// 6.5.2.3); Silver keeps which bytes are written (C11 6.2.6.1p6-7) and
// checks that a read reads only written bytes, and that a _Bool it reads
// is 0 or 1.
// pork-args: --silver
#include <stdbool.h>
#include <stdint.h>
#include <pork/annotations.h>

// The four bytes of f are u's; f may be a NaN or an infinity.
// rules: SLV-254, STN-268
// expect: silver
float pun(uint32_t b) {
  union { uint32_t u; float f; } x = { .u = b };
  return x.f;
}

// An infinity times zero is a NaN (SLV-10): f is not assumed finite.
// rules: SLV-254, SLV-10
// expect: stone: not silver (error): NaN on
float pun_times(uint32_t b) {
  union { uint32_t u; float f; } x = { .u = b };
  return x.f * 0.0f;
}

union B { unsigned char b[2]; uint32_t w; };

// b writes two of w's four bytes.
// rules: SLV-254
// expect: stone: not silver (error): read of union member 'w' reads bytes the active member 'b' does not write
uint32_t short_write(void) {
  union B x = { .b = { 1, 2 } };
  return x.w;
}

// A store to a part of b, which is not active, makes b active with only
// that byte written.
// rules: SLV-254
// expect: stone: not silver (error): read of union member 'w' reads bytes the active member 'b' does not write
uint32_t part_store(void) {
  union B x = { .w = 7 };
  x.b[0] = 1;
  return x.w;
}

// A copy is exactly as written as its source.
// rules: SLV-254
// expect: stone: not silver (error): read of union member 'w' reads bytes the active member 'b' does not write
uint32_t part_copy(void) {
  union B x = { .w = 7 };
  x.b[0] = 1;
  union B y = x;
  return y.w;
}

// rules: SLV-254
// expect: silver
uint32_t update(void) {
  union B x = { .w = 7 };
  x.w += 1;
  ++x.w;
  return x.w;
}

// A byte of w, read as b.
// rules: SLV-254
// expect: silver
unsigned char byte_of(uint32_t v) {
  union B x = { .w = v };
  return x.b[1];
}

// b was not active: the store makes it active with only b[0] written.
// rules: SLV-254
// expect: stone: not silver (error): read of union member 'b' reads bytes the active member 'b' does not write
unsigned char other_byte(uint32_t v) {
  union B x = { .w = v };
  // expect-warning: the assignment to 'x[0]' has no effect
  x.b[0] = 0;
  return x.b[1];
}

union Q { unsigned char c; bool f; };

// rules: SLV-254
// expect: stone: not silver (error): union member read gives an invalid _Bool
bool to_bool(unsigned char c) {
  union Q q = { .c = c };
  return q.f;
}

// rules: SLV-254
// expect: silver
bool to_bool_ok(unsigned char c) {
  PORK_PRE(c <= 1);
  union Q q = { .c = c };
  return q.f;
}

// An input has any member active, all its bytes written.
// rules: SLV-254
// expect: stone: not silver (error): read of union member 'w' reads bytes the active member 'b' does not write
uint32_t input(union B x) { return x.w; }

// rules: SLV-254
// expect: silver
uint32_t input_active(union B x) {
  PORK_PRE(PORK_ACTIVE(x.w));
  return x.w;
}

struct S { int tag; union B u; };

// rules: SLV-254
// expect: silver: requires non-null 'p'
uint32_t through(const struct S *p) {
  PORK_PRE(p->tag == 1 && PORK_ACTIVE(p->u.w));
  return p->u.w;
}

// rules: SLV-254
// expect: stone: not silver (error): read of union member 'w' reads bytes the active member 'b' does not write
uint32_t elements(int k) {
  PORK_PRE(k >= 0 && k < 3);
  union B xs[3] = { { .w = 1 }, { .w = 2 }, { .b = { 1, 2 } } };
  return xs[k].w;
}

// rules: SLV-254
// expect: silver
unsigned char in_loop(void) {
  union B x = { .w = 0 };
  for (int k = 0; k < 2; ++k) x.b[k] = (unsigned char)k;
  return x.b[1];
}

// rules: SLV-254
// expect: stone: not silver (not supported yet): Silver does not handle use of union member 'w' other than a read or a store yet
uint32_t pointer_to_member(void) {
  union B x = { .w = 3 };
  const uint32_t *q = &x.w;
  return *q;
}

struct Msg { unsigned char kind; union { uint32_t word; unsigned char bytes[4]; }; };

// An anonymous member: bytes[0] is a byte of word.
// rules: SLV-254, STN-268
// expect: silver
uint32_t anonymous(uint32_t w) {
  struct Msg m = { .kind = 1, .word = w };
  return m.word + m.bytes[0];
}
