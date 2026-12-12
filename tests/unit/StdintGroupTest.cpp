// STN-131: a compiler group that only provides the fixed-width integer types.
#include "../../adapters/clang/StdintGroup.hpp"  // plain text, no clang
#include <gtest/gtest.h>

namespace sg = pork::stdint_group;

TEST(StdintGroup, OldMsvcFallback) {
  EXPECT_TRUE(sg::fixedWidthIntegers(R"(#if defined HAVE_SOLARIS
#include <inttypes.h>
#elif defined _MSC_VER && _MSC_VER < 1600  // old compilers
#ifndef int8_t
typedef __int8 int8_t;
#endif
typedef unsigned __int32 uint32_t;
typedef signed __int64 int64_t;
#ifndef UINT32_MAX
#define UINT32_MAX _UI32_MAX
#endif
#define INT16_MIN _I16_MIN
#else
#include <stdint.h>
#endif)"));
  EXPECT_TRUE(sg::fixedWidthIntegers("#ifdef _MSC_VER\ntypedef __int16 int16_t;\n#else\n#include <cstdint>\n#endif"));
}

TEST(StdintGroup, AnythingElseRejects) {
  // Another width or sign than the name says.
  EXPECT_FALSE(sg::fixedWidthIntegers("#ifdef _MSC_VER\ntypedef __int64 int32_t;\n#else\n#include <stdint.h>\n#endif"));
  EXPECT_FALSE(sg::fixedWidthIntegers("#ifdef _MSC_VER\ntypedef __int32 uint32_t;\n#else\n#include <stdint.h>\n#endif"));
  EXPECT_FALSE(sg::fixedWidthIntegers("#ifdef _MSC_VER\ntypedef unsigned __int8 int8_t;\n#else\n#include <stdint.h>\n#endif"));
  // Other code in a branch.
  EXPECT_FALSE(sg::fixedWidthIntegers(
      "#ifdef _MSC_VER\ntypedef __int32 int32_t;\n#define FAST 1\n#else\n#include <stdint.h>\n#endif"));
  EXPECT_FALSE(sg::fixedWidthIntegers(
      "#ifdef _MSC_VER\ntypedef __int32 int32_t;\n#else\n#include <stdint.h>\nint helper();\n#endif"));
  EXPECT_FALSE(sg::fixedWidthIntegers("#ifdef _MSC_VER\ntypedef long int32_t;\n#else\n#include <stdint.h>\n#endif"));
  // A limit that is not the matching one.
  EXPECT_FALSE(sg::fixedWidthIntegers(
      "#ifdef _MSC_VER\ntypedef __int32 int32_t;\n#define UINT32_MAX 0xffff\n#else\n#include <stdint.h>\n#endif"));
  // Another header.
  EXPECT_FALSE(sg::fixedWidthIntegers("#ifdef _MSC_VER\ntypedef __int32 int32_t;\n#else\n#include <stddef.h>\n#endif"));
  // Only one side: nothing to compare.
  EXPECT_FALSE(sg::fixedWidthIntegers("#ifdef _MSC_VER\n#include <stdint.h>\n#endif"));
}
