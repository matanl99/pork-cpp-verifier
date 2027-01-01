// STN-260: the forms of a struct of C not decided yet are rejected, each
// with a reason that names the field and what it is.

struct Bits { unsigned a : 3; };
struct Flex { int n; int data[]; };
struct Anon { struct { int a; }; int b; };
struct __attribute__((packed)) Packed { char c; int i; };
struct At { _Atomic int a; };
struct Vol { volatile int a; };
struct Ptr { int *p; };
struct Deep { struct Ptr inner; };
union U { int i; int *p; };
struct HasU { union U u; };

// rules: STN-260
// expect: not-stone: parameter 'b' has type struct Bits (field 'a' of Bits is a bit-field (STN-260))
int bits(struct Bits b) { return (int)b.a; }

// rules: STN-260
// expect: not-stone: parameter 'f' has type const struct Flex * (field 'data' of Flex is a flexible array member (STN-260))
int flex(const struct Flex *f) { return f->n; }

// rules: STN-260
// expect: not-stone: parameter 'a' has type struct Anon (Anon has an anonymous struct member (STN-260))
int anon(struct Anon a) { return a.b; }

// rules: STN-260
// expect: not-stone: parameter 'p' has type struct Packed (Packed is packed (STN-260))
int packed(struct Packed p) { return p.i; }

// rules: STN-260
// expect: not-stone: parameter 'a' has type struct At (field 'a' of At is _Atomic (STN-260))
int atomic_field(struct At a) { return a.a; }

// rules: STN-260
// expect: not-stone: parameter 'v' has type struct Vol (field 'a' of Vol is volatile (STN-260))
int volatile_field(struct Vol v) { return v.a; }

// rules: STN-260
// expect: not-stone: parameter 'p' has type struct Ptr (field 'p' of Ptr is a pointer to non-const int (STN-260: only `const T *` is a pointer field of a struct of C, an observing pointer; one the struct may write through or free is ownership, not yet))
int pointer_field(struct Ptr p) { return p.p != 0; }

// rules: STN-260
// expect: not-stone: parameter 'd' has type struct Deep (field 'inner' of Deep has type struct Ptr (field 'p' of Ptr is a pointer to non-const int (STN-260: only `const T *` is a pointer field of a struct of C, an observing pointer; one the struct may write through or free is ownership, not yet)))
int nested_pointer(struct Deep d) { return d.inner.p != 0; }

// rules: STN-260, STN-268
// expect: not-stone: parameter 'h' has type struct HasU (field 'u' of HasU is a union: member 'p' of U is a pointer (STN-268))
int union_field(struct HasU h) { return h.u.i; }

// rules: STN-260, STN-268
// expect: not-stone: parameter 'u' has type union U (member 'p' of U is a pointer (STN-268))
int union_itself(union U u) { return u.i; }

// A struct without a tag or a typedef is named as the unnamed struct, once
// its type has been given with its place.
struct Nested { struct { int *p; } in; };
struct NestedUnion { struct { union { int i; int *x; } u; } in; };

// rules: STN-260
// expect: not-stone: (field 'p' of the unnamed struct is a pointer to non-const int (STN-260: only `const T *` is a pointer field of a struct of C, an observing pointer; one the struct may write through or free is ownership, not yet)))
int unnamed_pointer(struct Nested s) { return s.in.p != 0; }

// rules: STN-260, STN-268
// expect: not-stone: (field 'u' of the unnamed struct is a union: member 'x' of the unnamed union is a pointer (STN-268)))
int unnamed_union(struct NestedUnion s) { return s.in.u.i; }
