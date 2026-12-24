// A target where `int` has 16 bits. The same text is safe with a 32-bit int.
// flags: --target=msp430
// oracle: compile-only

// never-silver unchecked: scaled16(199) -- 199 * 200 = 39800 > 32767
int scaled16(int x) { return x % 200 * 200; }
