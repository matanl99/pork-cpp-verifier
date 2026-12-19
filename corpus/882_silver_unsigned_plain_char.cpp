// pork-args: --silver --extra-arg=-funsigned-char
//
// With -funsigned-char (and on targets where char is unsigned) a plain
// char holds 0 to 255. The provers are told so: 255 - x is 0 for x = 255.

// rules: SLV-2
// expect: stone: not silver: division by zero
int plain(char x) { return 12 / (255 - x); }

// rules: SLV-2
// expect: stone: not silver: division by zero
int explicit_unsigned(unsigned char x) { return 12 / (255 - x); }

// A plain char is never negative here.
// rules: SLV-2
// expect: silver
int plain_not_negative(char x) { return 12 / (x >= 0 ? 1 : 0); }

// rules: SLV-2
// expect: silver
int no_char(int x) { return x / 2; }
