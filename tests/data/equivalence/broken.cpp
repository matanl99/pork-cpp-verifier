// The equivalence check's self-test: a source that does not compile is an
// error, not an empty selection.
int broken(int a) { return a + ; }
