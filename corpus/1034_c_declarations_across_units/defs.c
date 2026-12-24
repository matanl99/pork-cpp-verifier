// C has no mangled names: two units may declare one function with types
// that do not match and the program still links, with undefined behaviour
// (C11 6.2.7p2). Every function that reaches it is rejected, here and in
// uses.c (STN-94).

// rules: STN-94
// expect: not-stone: a function with C linkage declared with different types
int returns_int(int a) { return a; }

// rules: STN-94
// expect: not-stone: a function with C linkage declared with different types
int takes_int(int a) { return a + 1; }

// rules: STN-94
// expect: not-stone: a function with C linkage declared with different types
int counted(int a) { return a + 2; }

// A definition with an empty list takes no parameters, as (void) does.
// rules: STN-94
// expect: stone
int no_parameters() { return 3; }

// A top-level qualifier on a parameter is not part of the type.
// rules: STN-94
// expect: stone
int qualified(int a) { return a + 4; }

// rules: STN-94
// expect: stone
int matching(int a) { return a + 5; }
