// STN-251: an attribute that Stone does not know on a declaration in
// another unit rejects the function too: the callers there are compiled
// with it. Whichever unit comes first.

// rules: STN-251
// expect: not-stone: a declaration at
int flat(int x) { return x + 1; }
// rules: STN-251
// expect: not-stone: that the compiler ignores
int kept(int x) { return x + 2; }
// rules: STN-251
// expect: stone
int plain(int x) { return x + 3; }
