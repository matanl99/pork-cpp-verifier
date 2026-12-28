// STN-260: pointer fields of a struct of C other than `const T *` and a
// `const struct E *` handle are rejected, each with a reason that names
// the field.

struct Mut { int *p; };
struct Void { const void *p; };
struct PtrPtr { const int **p; };
struct Fn { int (*f)(int); };
struct Arr { int *a[2]; };
struct Node { const struct Node *next; int v; };
struct G1 { const struct G2 *g; };
struct G2 { struct G1 g1; };
struct File;
struct Handle { struct File *f; };

// rules: STN-260
// expect: not-stone: parameter 'm' has type struct Mut (field 'p' of Mut is a pointer to non-const int (STN-260: only `const T *` is a pointer field of a struct of C, an observing pointer; one the struct may write through or free is ownership, not yet))
int mutable_target(struct Mut m) { return m.p != 0; }

// rules: STN-260
// expect: not-stone: parameter 'v' has type struct Void (field 'p' of Void is a void pointer (STN-260: only `const T *` is a pointer field of a struct of C))
int void_target(struct Void v) { return v.p != 0; }

// rules: STN-260
// expect: not-stone: parameter 'p' has type struct PtrPtr (field 'p' of PtrPtr is a pointer to a pointer (STN-260: only `const T *` is a pointer field of a struct of C))
int pointer_to_pointer(struct PtrPtr p) { return p.p != 0; }

// rules: STN-260
// expect: not-stone: parameter 'f' has type struct Fn (field 'f' of Fn is a function pointer (STN-260: only `const T *` is a pointer field of a struct of C))
int function_pointer(struct Fn f) { return f.f != 0; }

// rules: STN-260
// expect: not-stone: parameter 'a' has type struct Arr (field 'a' of Arr, an array whose element is a pointer to non-const int (STN-260: only `const T *` is a pointer field of a struct of C
int pointer_array(struct Arr a) { return a.a[0] != 0; }

// rules: STN-260, STN-172
// expect: not-stone: parameter 'n' has type struct Node (field 'next' of Node points to struct Node, which reaches Node (a link in a graph, not a loan, STN-172))
int list_node(struct Node n) { return n.v; }

// rules: STN-260, STN-172
// expect: not-stone: parameter 'g' has type struct G1 (field 'g' of G1 points to struct G2, which reaches G1 (a link in a graph, not a loan, STN-172))
int graph(struct G1 g) { return g.g != 0; }

// A handle that is not const is ownership (who closes it), not yet.
// rules: STN-260, STN-181
// expect: not-stone: parameter 'h' has type struct Handle (field 'f' of Handle is a pointer to non-const struct File
int mutable_handle(struct Handle h) { return h.f != 0; }
