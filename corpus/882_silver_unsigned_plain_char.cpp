// pork-args: --silver --extra-arg=-funsigned-char
//
// With -funsigned-char (and on targets where char is unsigned) a plain
// char holds 0 to 255. The C programs Silver proves take char to be signed,
// so no function is translated, also one without a char.

// rules: SLV-2
// expect: stone: not silver: cannot translate to C: plain char is unsigned for this target (-funsigned-char)
int plain(char x) { return 12 / (255 - x); }

// rules: SLV-2
// expect: stone: not silver: cannot translate to C: plain char is unsigned for this target (-funsigned-char)
int explicit_unsigned(unsigned char x) { return 12 / (255 - x); }

// rules: SLV-2
// expect: stone: not silver: cannot translate to C: plain char is unsigned for this target (-funsigned-char)
int no_char(int x) { return x / 2; }
