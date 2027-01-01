// STN-268, SLV-254: Stone takes a scalar union; until Silver checks the
// active member, it does not translate unions.
// pork-args: --silver
union U { int i; float f; };

// rules: STN-268, SLV-254
// expect: stone: not silver (not supported yet): Silver does not handle union U yet
int read_i(U u) { return u.i; }

// rules: SLV-1
// expect: silver
int plain(int x) { return x / 2; }
