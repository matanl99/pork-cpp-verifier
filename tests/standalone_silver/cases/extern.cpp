// A call to a function that is only declared. Nothing is known about it.
// oracle: compile-only

int unknown(int x);

// no-standalone -- the callee has no definition here
int calls_unknown(int x) { return x / 2 + unknown(x) % 2; }
