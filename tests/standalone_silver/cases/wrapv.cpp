// A build flag that changes the meaning of signed arithmetic. With -fwrapv
// nothing here is undefined, but the build is outside the standalone domain.
// flags: -fwrapv

// no-standalone -- defined only because of -fwrapv
int wrapping_succ(int x) { return x + 1; }

// never-silver: wrapping_quot(1, 0) -- -fwrapv does not define division by zero
int wrapping_quot(int x, int y) { return x / y; }
