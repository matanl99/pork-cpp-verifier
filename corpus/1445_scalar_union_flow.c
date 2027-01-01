// STN-268 in C: a scalar union is a value type, also as a field, an
// anonymous member of a struct, or an array element; a pointer member is
// not.
union U { unsigned int i; float f; };
struct Msg { unsigned char kind; union { unsigned int word; unsigned char bytes[4]; }; };
struct Wrapped { int tag; union U u; };
union Ptr { int *p; int i; };
struct HoldsPtr { int tag; union { int *p; int i; }; };

// rules: STN-268
// expect: stone
unsigned int bits_of(float x) {
  union U u = {0};
  u.f = x;
  return u.i;
}

// rules: STN-268
// expect: stone
unsigned char first_byte(struct Msg m) {
  m.word = 0x01020304u;
  return m.bytes[0];
}

// rules: STN-268
// expect: stone
float wrapped(struct Wrapped w) { return w.u.f; }

// rules: STN-268
// expect: stone
unsigned int second(void) {
  union U a[2] = {{0}, {0}};
  a[1].i = 7u;
  return a[1].i;
}

// rules: STN-268
// expect: not-stone: parameter 'u' has type union Ptr (member 'p' of Ptr is a pointer (STN-268))
int pointer_member(union Ptr u) { return u.i; }

// rules: STN-268, STN-260
// expect: not-stone: parameter 'h' has type struct HoldsPtr (HoldsPtr has an anonymous union member: member 'p' of the unnamed union is a pointer (STN-268))
int anonymous_pointer(struct HoldsPtr h) { return h.i; }
