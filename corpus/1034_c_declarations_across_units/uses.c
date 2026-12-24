double returns_int(int a);
int takes_int(long a);
int counted();
int no_parameters(void);
int qualified(const int a);
int matching(int a);

// rules: STN-94
// expect: not-stone: a function with C linkage declared with different types
int use_return(void) { return (int)returns_int(1); }

// rules: STN-94
// expect: not-stone: a function with C linkage declared with different types
int use_parameter(void) { return takes_int(1L); }

// A declaration without a prototype says nothing of the parameters.
// rules: STN-94
// expect: not-stone: a function with C linkage declared with different types
int use_unprototyped(void) { return counted(1); }

// rules: STN-94
// expect: stone
int use_matching(void) { return no_parameters() + qualified(1) + matching(2); }
