// STN-251: a diagnostic pragma that silences the warning for an attribute
// the compiler ignores would hide that attribute from Stone, so it is a
// pragma Stone does not know, for every function after it in the unit.

// rules: STN-251
// expect: stone
int before(int x) { return x; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-attributes"
// rules: STN-251
// expect: not-stone: #pragma clang diagnostic ignored at
__attribute__((noipa)) int hidden(int x) { return x; }
#pragma clang diagnostic pop
