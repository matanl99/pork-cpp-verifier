// STN-39 (omtolkning av bitar): std::bit_cast<To>(from) där källan saknar
// utfyllnad och båda är skalärer eller arrayer av dem. Flyttal ger antagandet
// `iec559 T`; att bitarna är en bool eller en enum prövar Silver (SLV-11).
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
// bool och en enum utan fast typ: värdet prövas i Silver (SLV-11).
// rules: STN-39
// expect: stone: assuming std::bit_cast
bool cast_to_bool(unsigned char c) { return std::bit_cast<bool>(c); }
enum Plain { plain_a, plain_b };
// rules: STN-39
// expect: stone: assuming std::bit_cast
Plain cast_to_enum(unsigned u) { return std::bit_cast<Plain>(u); }
enum class Fixed : unsigned { a, b };
// rules: STN-39
// expect: stone: assuming std::bit_cast
Fixed cast_to_fixed(unsigned u) { return std::bit_cast<Fixed>(u); }
// rules: STN-39
// expect: not-stone: std::bit_cast reinterprets a value of type Pad
unsigned long long cast_padded(const Pad& p) { return std::bit_cast<unsigned long long>(p); }
// A struct of integers without padding: every bit pattern is a value.
// rules: STN-39
// expect: stone: assuming std::bit_cast
P cast_to_struct(unsigned long long u) { return std::bit_cast<P>(u); }
// rules: STN-39
// expect: stone: assuming std::bit_cast
unsigned long long cast_from_struct(const P& p) { return std::bit_cast<unsigned long long>(p); }
struct Flagged { int n; bool on; char pad[3]; };
// rules: STN-39
// expect: not-stone: std::bit_cast gives a value of type Flagged, which holds a bool
Flagged cast_to_flagged(unsigned long long u) { return std::bit_cast<Flagged>(u); }
struct Wide { char c; char d; short s; float f; };
// rules: STN-39
// expect: not-stone: std::bit_cast gives a value of type Wide, which holds a floating-point value
Wide cast_to_wide(unsigned long long u) { return std::bit_cast<Wide>(u); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"float_bits_cast", [] { return float_bits_cast(1.0f) == 0x3f800000u ? 0 : 1; }},
    {"from_bits_cast", [] { return from_bits_cast(0x3f800000u) == 1.0f ? 0 : 1; }},
    {"signed_cast", [] { return signed_cast(0xffffffffu) == -1 ? 0 : 1; }},
    {"cast_to_bool", [] { return cast_to_bool(1) ? 0 : 1; }},
    {"cast_to_fixed", [] { return cast_to_fixed(7u) == static_cast<Fixed>(7u) ? 0 : 1; }},
    {"cast_from_struct", [] { return cast_from_struct(cast_to_struct(0x0000000700000003ull)) == 0x0000000700000003ull ? 0 : 1; }})
#endif
