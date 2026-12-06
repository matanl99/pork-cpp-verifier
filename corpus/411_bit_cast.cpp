// STN-39 (omtolkning av bitar): std::bit_cast<To>(from) där källan saknar
// utfyllnad och varje bitmönster är ett värde av To. Flyttal ger antagandet
// `iec559 T`.
// std-trust: builtin
#include <bit>

struct Pad { char c; int n; };
struct P { int x; int y; };

// rules: STN-39
// expect: stone: assuming iec559 float, std::bit_cast
unsigned float_bits_cast(float f) { return std::bit_cast<unsigned>(f); }
// rules: STN-39
// expect: stone: assuming iec559 float, std::bit_cast
float from_bits_cast(unsigned u) { return std::bit_cast<float>(u); }
// rules: STN-39
// expect: stone: assuming std::bit_cast
int signed_cast(unsigned u) { return std::bit_cast<int>(u); }
// rules: STN-39
// expect: not-stone: std::bit_cast gives a value of type bool, for which not every bit pattern is a value
bool cast_to_bool(unsigned char c) { return std::bit_cast<bool>(c); }
// rules: STN-39
// expect: not-stone: std::bit_cast reinterprets a value of type Pad
unsigned long long cast_padded(const Pad& p) { return std::bit_cast<unsigned long long>(p); }
// Omtolkning till en struct ligger utanför regeln.
// rules: STN-39
// expect: not-stone: std::bit_cast gives a value of type P
P cast_to_struct(unsigned long long u) { return std::bit_cast<P>(u); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"float_bits_cast", [] { return float_bits_cast(1.0f) == 0x3f800000u ? 0 : 1; }},
    {"from_bits_cast", [] { return from_bits_cast(0x3f800000u) == 1.0f ? 0 : 1; }},
    {"signed_cast", [] { return signed_cast(0xffffffffu) == -1 ? 0 : 1; }})
#endif
