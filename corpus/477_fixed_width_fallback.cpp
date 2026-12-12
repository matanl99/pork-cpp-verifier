// STN-131: a group under a condition on the compiler that only provides the
// fixed-width integer types (typedefs of __intN for an old MSVC, the
// standard header otherwise, and the matching limits) gives the same types
// in every branch: it is no code chosen by the compiler.
#if defined UNITS_ON_OLD_SYSTEM
#include <inttypes.h>
#elif defined _MSC_VER && _MSC_VER < 1600
#ifndef int32_t
typedef __int32 int32_t;
#endif
#ifndef uint16_t
typedef unsigned __int16 uint16_t;
#endif
#ifndef UINT16_MAX
#define UINT16_MAX _UI16_MAX
#endif
#else
#include <stdint.h>
#endif

// rules: STN-131
// expect: stone
int32_t halve(int32_t value) { return value / 2; }

// rules: STN-131
// expect: stone
bool is_full(uint16_t count) { return count == UINT16_MAX; }

// A group whose branch declares anything else stays code chosen by the
// compiler.
#if defined _MSC_VER
typedef __int64 wide_t;
#define WIDE_FAST 1
#else
typedef long long wide_t;
#endif

// rules: STN-131
// expect: not-stone: declared under a condition on _MSC_VER
wide_t widen(int32_t value) { return value; }
